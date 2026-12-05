# PLAN v28 — Export Stems + Master WAV 24/48kHz (exploitable Claude Code)

**Branche** : `arena/v28-export` depuis `master 8c773ec`  
**Objectif** : `Menu → Export Stems/Master` → dossier `Export/<ProjectName>_S<nn>/` avec `9 WAV` (slots) + `00_Master.wav` (mix complet Dub Delay + Serum) en **WAV 24-bit 48kHz**, durée = **1 cycle** = `max(trackBarCounts)*16` steps (ex: 4 mesures si PAD=4 barres). Fait par l'app, pas de passage DAW externe obligé.

---

## Autocritique (inline) du plan v27 → correctifs v28

- **v27** laissait `captureCurrentScene` ne pas toucher `isGainManual` (garde-fou OK) mais n'expliquait pas pourquoi : **v28 garde-fou explicite** : `renderStems` **ne passe jamais** par `captureCurrentScene` ni `syncV2Scene` — il snapshot `SceneData` + `ProjectData` en message thread et rend **offline** sur copie isolée (pas de mutation `SlotPlayer`/`AudioGraph` live).
- **v27** skip AI `if(isGainManual) continue` était binaire (tout ou rien) — **v28** ne réutilise pas ce skip : l'export rend **exactement ce qui est entendu** (`userGain` appliqué), pas ce que l'AI aurait voulu. Pas de re-trigger AI pendant export.
- **v27** doc bumpée v20→v27 mais `README` parlait encore de `v1–v19` — **v28** ne bump **pas** `kFormatVersion` (export ne touche pas `.saxfx`). Garde-fou : `ProjectLoader::save` inchangé.

---

## Garde-fous (non négociables)

1. **Jamais sur audio thread** : `renderStems` tourne dans `std::thread`/`juce::ThreadPool` dédié, écriture WAV via `juce::WavAudioFormat` writer hors audio thread. Pas de `setSlotGain`/`setSlotMuted` pendant export.
2. **Pas de mutation live** : snapshot `sceneStore_.getScene(idx)` + `serumHost_.getState()` **copiés** en message thread avant lancement worker. Le worker possède son propre `SlotPlayer`/`AudioGraph` temporaire ou utilise `EngineFacade::renderOffline()` isolé — ne touche pas `facade_.graph_` live.
3. **Format projet inchangé** : `kFormatVersion` reste **27**. Aucune écriture `isGainManual` pendant export.
4. **Annulation sûre** : `std::atomic<bool> cancelFlag` checké chaque bloc 512 samples ; `stop()` joint le thread, pas de `terminate`.
5. **Durée déterministe** : `numSamples = maxBarCounts * 16 * samplesPerStep` avec `samplesPerStep = 60.0 / bpm / 4 * sampleRate` (16e). + **tail 2s** pour Dub Delay sur Master seulement (Stems = dry, pas de tail).
6. **Slots vides** : skip fichier (pas de WAV vide) mais log `DBG: skip slot 3 empty`. Master = somme des slots non vides + Serum.
7. **Serum offline** : si `serumHost_.isLoaded()` → rendu Serum via `SerumHost::processBlock` offline **même sampleRate** que projet (48kHz). Si Serum indispo en offline → log warning et Master sans Serum, Stems inchangés.

---

## Fichiers touchés

- `src/engine/EngineFacade.h/.cpp` : ajout `renderStems(int sceneIdx, double sampleRate, int numBars, CancelFlag&, ProgressCB)` — API offline (nouvelle méthode, pas de modif `prepareToPlay`).
- `src/MainComponent.cpp/.h` : menu `Export Stems/Master` (`juce::PopupMenu` ou `MenuBar`), `FileChooser` dossier, `ProgressWindow` + `cancelFlag`, copie snapshot avant worker.
- `src/project/ProjectData.h` : **aucun bump** (juste commentaire `// v27`).
- `docs/project-format.md` : **ne pas toucher** (v27 reste actuel).
- `README.md` / `AGENTS.md` : ajouter section `## Export` (1 paragraphe, pas de version bump).
- `src/dsp/SerumHost.h` : vérif `processBlock` thread-safe offline (lecture seule `state`).

**Checklist greps (à mettre en tête du prompt Claude Code) :**
```
grep -rn "kFormatVersion\|ProjectLoader::save\|captureCurrentScene\|syncV2Scene" src/
grep -rn "setSlotGain\|setSlotMuted\|prepareToPlay\|processBlock" src/engine/
grep -rn "renderStems\|isGainManual\|isSerumGainManual" src/
grep -rn "WavAudioFormat\|FileChooser\|ProgressWindow" src/
```

---

## Points d'étape (1 étape = 1 commit pushable, user fait le geste PC)

### Étape 1 — Squelette offline + menu (diag-only)
- Ajoute `EngineFacade::renderStems()` qui **ne rend rien** (retourne faux WAV silence 1s) mais vérifie snapshot + cancel + progress CB.
- Ajoute `MainComponent::doExportStems()` : `FileChooser` dossier → snapshot → lance worker → `ProgressWindow` modale → joint.
- **Test PC 1** : `Menu → Export` → choisis `Bureau/ExportTest` → barre 0→100% → dossier créé avec `00_Master.wav` silence 1s (vérif header `soxi` ou VLC). Colle log `DBG: export start scene 0 bars 4`.

### Étape 2 — Rendu Stems dry (sans Dub Delay, avec userGain)
- Worker rend chaque slot **dry** : lit PCM depuis `WaveformCache`/`SlotPlayer` snapshot, applique `userGain` + `pan` + trim + pitch, écrit WAV 24/48kHz.
- Slots vides skippés.
- **Test PC 2** : scène `KICK 1 barre + PAD 4 barres` → Export → 2 WAV Stems présents, durée `4*16 steps` = 8s à 120BPM, PAD = 4× plus long que KICK mais aligné au début. Master toujours silence (normal).

### Étape 3 — Master mix + Dub Delay + Serum + tail
- Worker mix `Stems` → `AudioGraph` offline (même `slotMix` que live) + `DubDelay` + Serum → Master WAV avec tail 2s. Normalise Master à **-0.3 dBFS peak** (pas les Stems).
- **Test PC 3** : même scène + Dub Delay ON (feedback 0.4) + Serum preset → Export → `00_Master.wav` dure `cycle + 2s`, tail audible, peak ≈ -0.3dB (Audacity → Analyse → Contrast). Stems inchangés.

### Étape 4 — Docs + finalisation
- `README.md` : section `### Export Stems/Master (v27)` + `AGENTS.md` : 1 ligne `Export` dans table `Fichiers souvent touchés`.
- Pas de bump `kFormatVersion`.
- **Test PC 4** : `Cancel` mid-render → pas de crash, dossier partiel supprimé. Export annulé → log `DBG: export cancelled at 47%`.

---

## Tests (automatiques + manuels)

**Automatiques (EngineTests) :**
- `WAV header 24/48kHz` : `renderStems( scene 1b KICK )` → fichier `fmt chunk = 24-bit, 48000Hz, stereo` + `numSamples = expected`.
- `Master peak -0.3dB` : bruit blanc 0dB → Master peak ≤ -0.3dB après normalisation.
- `Cancel` : lance render 10s, cancel à 10% → thread joint <100ms, pas de write après cancel.

**Manuels (PC user, 1 étape à la fois) :**
- **SMOKE_EXPORT_1.md** (référence, pas support lecture) : `ExportTest` silence 1s → header OK.
- **SMOKE_EXPORT_2.md** : `KICK+PAD` → durées alignées, pas de WAV vide.
- **SMOKE_EXPORT_3.md** : Dub Delay tail 2s + Serum présent dans Master mais pas dans Stems.
- **SMOKE_EXPORT_4.md** : Cancel sans crash.

**Division travail** : user exécute smoke sur Windows/JUCE (arbre figé), assistant juge logs (pas de grep demandé à user).

---

## Risques & parades

- **Serum offline non supporté VST3** → fallback : log `Serum offline not available — Master without Serum` et Master = somme Stems + Dub Delay. Non bloquant.
- **SampleRate mismatch 44.1k→48k** → resample Hermite déjà dans `StretchConform`, réutilisé offline. Test : sample 44.1k → export 48k = pas de pitch shift.
- **Long render (>8 barres) bloque UI** → progress CB toutes les 512 samples + `MessageManager::callAsync` pour UI, pas de `sleep` audio thread.

---

## Critères d'acceptation v28

- `Menu → Export Stems/Master` → dossier `Export/<ProjectName>_S<nn>/` avec `N WAV Stems` (N = slots non vides) + `00_Master.wav` 24/48kHz, durée = `maxBarCounts*16 steps + 2s tail Master`.
- Stems = dry + `userGain` (isGainManual respecté), Master = mix + Dub Delay + Serum + normalisé -0.3dB.
- Cancel mid-render = joint propre, pas de crash.
- `kFormatVersion` reste 27, aucun `.saxfx` modifié par export.
