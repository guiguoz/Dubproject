# CLAUDE.md — DubEngine / SaxFX Live

Fichier de contexte pour assistants IA. Lire aussi [AGENTS.md](AGENTS.md) (architecture,
threading, pipeline audio) et [README.md](README.md) (features, build, roadmap).

---

## Résumé projet (30 secondes)

Application **desktop JUCE C++17** de performance live **dub techno**.
- Instrument : **AKAI EWI** (vent MIDI) → déclenchement MIDI du sampler
- Playback : **sampler 9 slots** piloté par step sequencer (jusqu'à 512 pas/track)
- IA intégrée : classifieur ONNX (8 types) + optimiseur de mix ONNX (8 slots)
- **Synth VST3 : Serum V2 + SWAM Trumpet** hostés via `SerumHost` (hôte VST3 générique — charge n'importe quel VST3)
- **8 scènes** avec transitions adaptatives (crossfade variable 120–600 ms)

---

## Build & exécutable

```bash
cmake -B build -DJUCE_ASIO_SDK_PATH=third_party/ASIO   # ASIO optionnel
cmake --build build --config Release --target SaxFXLive
# Binaire : bin/SaxFX Live.exe   ← pas dans build/, dans bin/
```

Tests : `cmake --build build --config Release --target SaxFXTests`

---

## Ce qu'un AI dev doit savoir (non-obvious)

### 1. Slots ont des rôles sémantiques fixes

| Slot | Rôle | Notes |
|------|------|-------|
| 0 | MST (master loop) | Toujours actif |
| 1 | BSS (bass) | |
| 2 | KCK (kick) | |
| 3 | SNR (snare) | |
| 4 | HAT (hihat) | |
| 5 | PAD | Delay send élevé (0.8) |
| 6 | SYN (synth sample) | |
| 7 | PRC (percussion) | |
| 8 | DRM (boucle Serum / loop) | Heuristique uniquement — ONNX couvre 0–7 |

**Ne pas re-classer les slots via AiContentClassifier** — leurs types sont fixés à la
création de scene. Slot 8 = `ContentType::LOOP` en dur.

### 2. Threading — règles strictes

```
Audio thread   → lit atomiques, files SPSC (LockFreeQueue), jamais de malloc/lock
Message thread → écrit états, charge samples, appelle prepare(), UI, timerCallback
Worker threads → ONNX inference, BPM detection, pitch shifting
```

- **Double-buffer Sampler** : GUI écrit dans `data[1-activeDataIdx]`, flip atomique côté audio.
  → Ne jamais écrire dans `data[activeDataIdx]` depuis le GUI.
- **Double-buffer StepSequencer** : `prepareStepBuffer()` écrit dans `swapBufs_[writeSlot]`,
  `flipIfPrepared()` fait le swap atomique dans le callback.
  → Ne jamais modifier `swapBufs_` directement.
- **SpinLock Serum** : `serumSnapLock_` doit protéger tout appel à `FeatureExtractor::extract()`
  dans `timerCallback()`.

### 3. Double SceneStore — MC-side vs engine-side

Il existe **deux copies** de chaque `SceneData` :

| Copie | Accès | Mise à jour |
|-------|-------|-------------|
| `sceneStore_.getScene(idx)` (MC-side) | `MainComponent` uniquement | `onStepChanged`, `onVolumeChanged`, etc. |
| `facade_.scene(idx)` (engine-side) | `EngineFacade` + transition engine | `syncV2Scene(idx)` ou `syncV2Scenes()` |

**Règle critique :**
- `onStepChanged` / `onTrackBarCountChanged` mettent à jour MC-side + `writePatterns_` **mais PAS** `facade_.scene(idx).steps`.
- `prepareDirectPlan` lit `facade_.scene(toIdx).steps` (et `from.steps` pour le diff) — sync `steps` + `trackBarCounts` des deux scènes depuis MC-side avant d'appeler `prepareDirectPlan`.
- **Ne jamais appeler `syncV2Scene(idx)` juste avant `prepareDirectPlan`** : recalcule `cfg.active` depuis les steps, peut diverger de l'état audio live → Leave/Enter incorrects → Breakdown policy → fades avant frontière = coupure son.
- Sync correct : copier uniquement `esEng.steps = scMC.steps; esEng.trackBarCounts = scMC.trackBarCounts;` pour chaque scène — sans toucher `cfg.active`.
- `cfg.active` des deux scènes est posé par leur dernier `applyScene` (via `syncV2Scene` complet) et reflète l'état audio live ; ne pas l'écraser en navigation.

### 4. Crossfade adaptatif (SceneManager)

`SceneManager::armAdaptiveCrossfade()` choisit durée + courbe via `chooseProfile()` (public) :

| from → to | Durée | Courbe | Ressenti |
|-----------|-------|--------|---------|
| Musical → Calme | 600 ms | EaseIn (cubique) | fondu dramatique |
| Calme → Musical | 80 ms | EaseOut (cubique) | attaque percutante |
| Musical → Musical | 250 ms | Linéaire | blend propre |
| Calme → Calme | 350 ms | Smoothstep | glissement organique |

Énergie = `SceneManager::computeSceneEnergy(SceneData&)` — 0.0 (silence) à 1.0 (tous slots pleins).
Seuil musical/calme : `kT = 0.15f`.

**Gain floor** : pour les profils lents (Musical→Calme, Calme→Calme), les slots dont le
gain de départ est 0 sont floored à –60 dB (0.001f) pour éviter une attaque molle.
Appliqué dans `applyScene()` avant `armAdaptiveCrossfade`.

**Sidechain automatique** : après `triggerAI()`, kick → bass/pad/synth/loop (max 4 paires)
configuré dans `onTypesDetected`. Guard anti-rebuild si la config n'a pas changé.
API : `Sampler::setSidechainPair(source, target)` / `clearSidechain()` — GUI thread uniquement.

### 5. SerumHost — format état VST3

- `getProgramName(getCurrentProgram())` retourne toujours **"Prog 1"** (capital P) —
  Serum V2 VST3 ne remonte pas le vrai nom via l'API standard JUCE.
- **Auto-détection implémentée** : `getCurrentPresetName()` parse le bloc binaire VST3 :
  - Raw state : 8 octets header (`"VC2!" + int32`) + XML `<VST3PluginState>`
  - Enfants `<IComponent>` / `<IEditController>` : base64 JUCE → binaire `"XferJson\0"` + int64 + JSON
  - Champ `"presetName"` dans le JSON de `<IEditController>` → nom réel du preset
- Fallback `presetNameSource_ = Manual` : si l'utilisateur saisit un nom manuellement,
  il n'est jamais écrasé par le scan automatique.

- **Ne jamais appeler `serumHost_.setState()` avec la fenêtre du plugin ouverte** : passer par
  `MainComponent::restoreSerumState()` (Serum 2.0.23 plante ensuite en se dessinant).

### 6. Quantification des transitions de scène

- **Frontière = fin du cycle de la scène courante**, pas la prochaine mesure :
  `planTransitionBoundary(ts, from)` (`engine/SceneTransitionPlan.h`) →
  `sceneCycleSteps()` = plus longue piste (`trackBarCounts × 16`), `nextCycleStep()`
  (`engine/Transport.h`). Utilisé par `EngineFacade::prepareDirectPlan()` **et**
  `TransitionEngine::requestTransition()` (chemin offline). Ne jamais revenir à
  `nextBoundary(ts, 16)` pour une navigation : les scènes multi-mesures étaient coupées
  au milieu de leur pattern.
- **La scène entrante redémarre sur son step 0** : `stageStepBufferForBoundary(buf, sample,
  boundaryStep)` → `Sequencer::stageForBoundary(..., boundaryStep)` pose `phaseBase_[slot]` ;
  l'index joué est `(step - phaseBase) mod numSteps`. Le recalage couvre toutes les pistes
  de la scène entrante. `clearStaged()` remet la base à 0 (play/stop/setCurrentScene).
- **Playhead UI** : `facade_.getTrackStep(t)` (base de phase moteur). Ne JAMAIS recalculer
  `getCurrentStep() % numSteps` côté UI.
- **Null-test** : les scènes de la fixture sont toutes à 1 mesure → cycle 16 pas →
  `nextCycleStep` ≡ `nextBoundary` ; un correctif de timing ne doit pas modifier le rendu
  de référence (vérifié : hashAudio/hashRms inchangés).

### 7. Conventions importantes

- **Assistant mélodie** (`midi/MelodyAssistant.h`, C++ pur, testé) : EWI et clavier MIDI →
  `MidiManager::consumeSynthMidi` → assistant (off / accord / motif rythmé / motif aéré / continuer) →
  `serumMidiBuffer_` → Serum. Tonalité = KEY + MODE du projet (Dorian si la gamme affichée est
  Dorian et le mode Minor). `render()` lit `facade_.transportSnapshot()` et doit donc tourner
  AVANT `facade_.processBlock()`. Mode non sauvegardé dans `.saxfx`.
  En lecture, les motifs sont calés sur la mesure (`pas du transport % 32`), pas sur l'appui.
  « Continuer » retient les 4 dernières mesures jouées et les prolonge 4 à 8 mesures, à partir d'un
  premier temps, après un silence adapté au débit (`largestGap()`) ; rejouer reprend la main.
- **Clavier à l'écran** (`keyboard_`, zone SERUM) : `MidiManager::playSynth` → même chemin que le
  clavier MIDI, donc par l'assistant. Le clavier dessiné dans la fenêtre de Serum, lui, reste dans
  le plugin : l'app ne voit pas ces notes.
- **Clavier MIDI** : note mappée à un slot → sampler, sinon → Serum. CC non transmis à Serum
  sauf CC1 (CC64 = panic).
- **`processAdd` = wet-only additif** : ne pas remplacer le buffer de sortie.
- **Delay sends** : configurés par l'IA (`SmartSamplerEngine::onTypesDetected`), ne pas
  exposer de contrôles manuels pour ces paramètres.
- **Ducking désactivé par défaut** : activer via `dspPipeline_.setDuckingEnabled(true)`.
- **BPM global** : partagé par toutes les scènes. `setBpm()` une seule fois.
- **Plein écran** : double-clic sur zone vide de l'UI → fullscreen ;
  Escape → retour fenêtre (géré dans `Main.cpp::MainWindow::keyPressed`).
- **`SpatialVisualization` supprimée** : composant retiré (cercles KICK/BASS invisibles, inutilisable). `applyScene()` ne gère plus de visualisation spatiale.
- **Thème Satin Dark & Bleu Glacier** : palette centralisée dans `Colours.h`. Couleurs sémantiques : `aiBadge #67E8F9` (accents texte), `neonCyan #22D3EE` (LEDs/glow), `cardBorder #193547` (séparateurs/pads off), `bgInput #04080C` (zones encastrées). VU-mètres full glacier (plus de rouge). Step-pads : 3 familles — Cyan Glacier `#22D3EE` (MST/KCK/SYN), Bleu Arctique `#38BDF8` (SNR/PAD/PRC), Teal Givré `#2DD4BF` (BSS/HAT/DRM). Boutons JUCE standard via `SaxOsLookAndFeel::drawButtonBackground()` : gradient satin + reflet interne ; couleur active = `buttonOnColourId.brighter/darker` → chaque piste garde sa teinte.
- **Magic mix normalise Serum** : après chaque run IA, si Serum est chargé et actif
  (RMS > 0.01), `serumUserGain_` est calé vers −14 dBFS RMS (`kSerumTargetRms = 0.20`),
  clampé à `[0.2, 3.0]`. Persisté dans `sc.serumGain`. Les réglages MIDI learn manuels
  ne sont PAS écrasés entre deux runs IA.
- **PingPongDelay morphing** : `SceneManager::startDubDelayMorph(from, to, 4000f)` interpole
  feedback/wet/tone/drive sur 4 s lors de chaque changement de scène (sequencer en marche).
  `applyDubDelayMorph(t)` appelé depuis `timerCallback()`. Params persistés dans `.saxfx` v20.
- **clearSlot** : `loaded=false` + stop immédiat des 2 voix ; les steps restent en mémoire.
- **Downmix PCM** : tous les sites de chargement (MainComponent + SmartSamplerEngine) utilisent le pattern `numCh > 1 ? (L+R)*0.5 : copy`. Ne jamais passer `buf(1, n)` / `read(..., false)` directement — les fichiers stéréo seraient tronqués au canal gauche.
- **`SmartSamplerEngine::processSlotData` — 3 passes** : Pass 1 = BPM stretch via `WsolaShifter::resampleHermite()` (Catmull-Rom, qualité > interpolation linéaire) ; Pass 2 = correction pitch WSOLA ; Pass 3 = crop barre. L'ancienne `resample()` linéaire est conservée en legacy non-appelée.
- **Autosave** : toutes les 60 s (1800 ticks × 33 ms), rotation 3 slots (`autosave.0/1/2.saxfx` dans `%APPDATA%/DubEngine/`). `doAutosave()` aussi appelé dans `~MainComponent()` → sauvegarde à la fermeture propre. Indicateur "AUTOSAVED" fade 4 s via `autosaveFadeTimer_`.

---

## Backlog / blocages connus

| Item | Statut | Piste |
|------|--------|-------|
| Nom preset Serum | Résolu — auto-détection via parsing XML/JSON de l'état VST3 (v18) + fallback click-to-edit Manuel | — |
| **Crack audio Free mode** | Résolu (v30) — 3 mécanismes : (1) `xfGainStart = 1 - xfGain_old` au trigger → somme V_old+V_new = 1.0. (2) Fade-V appliqué à toutes les voix y compris `fadingOut` → V_old → xfGain≈0 avant fin sample. (3) Voix `fadingOut` désactivées en fin de sample (pas de wrap) → pas de discontinuité `pcm[N-1]→pcm[0]`. Résidu perceptible sur sample seul sans mix, masqué en contexte musical. | — |
| **AutoMix saturation** | Résolu — 3 passes : peak-hold 400 ms + plafond −6 dBFS + max boost 9→6 dB (commit `a44f001`). Puis V2 : LUFS K-weighting BS.1770 (high-shelf +4 dB@1500 Hz + HP 100 Hz sur RMS), paramètre `authority [0,1]` (`facade_.setAutoMixAuthority()`), pré-amorçage scène B via `preArmEntering()` avant `armWithPlan` (commit `1ca9e26`). | UI slider authority à brancher (optionnel) |
| **Slot bleeding (Free mode)** | Résolu — `applySceneInternal` skip (`clearSlot`) les slots dont `cfg.active == false` (pas de steps en scène B). | — |
| ONNX slot 8 | Heuristique uniquement (`ContentType::LOOP` en dur, gain 0.55, EQ neutre) | Retrain sur 9 slots — tensor `[1,48]→[1,54]`, dataset + Python env requis |
| MIDI CC DubDelay Tone/Drive/Div/Freeze | Non implémenté — 13 targets actuels couvrent Send/Wet/Feedback | Ajouter 4 entrées enum `MappingTarget` + 4 cas `applyMappingValue()` — ~2 h, aucune dépendance |
| Pitch tracking F0 (YIN) | **Non implémenté** — `FeatureExtractor` fait uniquement centroïde/bandes/crest, pas de détection F0 | Nouveau `PitchDetector.h/.cpp` (algo YIN) + retrain ONNX (7 features/slot) — dépend dataset |
| Serum auto-gain | Implémenté dans `onDone` | `targetGain = 0.20 / rms`, clampé `[0.2, 3.0]` |

---

## Fichiers clés à connaître

| Fichier | Rôle |
|---------|------|
| `src/MainComponent.cpp` | ~2900 lignes — orchestrateur central. Chercher par section commentée `──`. |
| `src/dsp/SceneManager.h` | Scènes + crossfade adaptatif (tout en ligne dans le header) |
| `src/dsp/DspPipeline.cpp` | Pipeline audio stéréo complet |
| `src/dsp/Sampler.h` | Double-buffer, lock-free, stop modes |
| `src/dsp/StepSequencer.h` | Patterns + quantisation bar-boundary |
| `src/dsp/SerumHost.h/.cpp` | Hôte VST3 + AudioProcessorListener |
| `src/ui/ScaleStaffComponent.h/.cpp` | Portée musicale (gammes jouables selon tonalité) |
| `src/ui/Colours.h` | Palette UI — **Satin Dark & Bleu Glacier** : `background #060B10`, `aiBadge #67E8F9`, `neonCyan #22D3EE`, `cardBorder #193547`, VU glacier |
| `src/ui/SaxOsLookAndFeel.h/.cpp` | Thème JUCE — boutons satin `#152836→#0B1620`, actifs `buttonOnColourId.brighter→darker`, reflet interne |
| `src/ui/AutoMixBadge.h` | Badge pill AutoMix (Disabled/Working/Active) — remplace PixelCloudComponent |
| `src/engine/AutoMixDub.h/.cpp` | AutoMix V2 — LUFS RMS, sidechain kick, gain/send rampes, authority, pré-amorçage |
| `docs/project-format.md` | Schéma JSON `.saxfx` v26 |

---

## Format projet `.saxfx`

Version courante : **v26** (`"version": 26` en JSON).
Migrations v1→v26 dans `ProjectLoader.cpp`. Ne jamais baisser la version.
Slot guard : rejette `slot >= 9` au chargement.
Migration v19 : tout `userGains[i] < 0.50` sur slot non vide est réinitialisé à 1.0
au chargement pour les projets v≤18 (ancienne calibration IA trop basse — snare/hat).
