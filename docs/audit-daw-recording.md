# Audit — Enregistrer ce qui sort de l'app directement dans le DAW

**Date :** 2026-12-05  
**Branche :** `arena/ec7c3968-dubproject` (base `230d538` → head `62ebc12`, export retiré)  
**Objectif :** pouvoir capturer dans le DAW (Ableton/Reaper/etc.) exactement le mix entendu dans SaxFX Live, sans export fichier.

---

## 1. Contexte et décision

L'export fichier `v28` (9 stems + `00_Master.wav`, 48 kHz/24-bit, 1 boucle + tail 2 s, normalize -0.3 dB) a été abandonné :

- **Rendu naïf (`exportStemsDry`) :** placement PCM `gStep * samplesPerStep` + `resampleMono` linéaire (`pow(2, semitones/12)`). Problèmes : change la durée, ignore `sampleRate` source (44100→48000 = +1.5 st), ignore `timeRatio`/`loopBeats`, pas de `SignalsmithStretch` → tonalité fausse sur PAD/SYN.
- **Tentative rendu fidèle (`exportFaithful` via `EngineFacade` offline) :** `prepare(48k/512)` + `reloadSlotPcm` + `setSlotMixState` + `StepBuf` + `prepareStepBuffer` + `processBlock` loop. Corruption `MainComponent.cpp` par patch Python (anonymous-namespace, braces cassées → `C2059`/`C2143` sur PC). Revert forcé à `62ebc12`.
- **Leçon :** l'export offline fidèle duplique tout le moteur temps-réel (Transport, SlotPlayer, StretchConform, PingPongDelay, AutoMix, Serum). C'est la même complexité que le moteur lui-même, donc fragile et coûteux à maintenir. L'utilisateur veut **le master exact de l'app**, pas une ré-implémentation.

**Nouvelle stratégie : ne plus exporter, diffuser l'audio temps-réel vers le DAW.** Le moteur reste unique (pas de divergence offline).

---

## 2. Audit de l'existant (ce qui est déjà en place)

### 2.1 Pipeline audio actuel

```
EWI (MIDI USB) → MidiManager (CC, slot trigger)
EWI/sax analogique (Scarlett Solo, 1 ch in) → MainComponent::getNextAudioBlock (left)
Serum VST3 (host interne, src/dsp/SerumHost) → getOutputBuffer() (stéréo)
        ↓
MainComponent (AudioAppComponent, 1 in / 2 out)
  prepareToPlay(sampleRate, blockSize) → facade_.prepare() + facade_.setSerumHost() + facade_.startMixThread() + fade 80 ms
  getNextAudioBlock(buffer):
    1. capture dry EWI (v2InputScratchL/R)
    2. serumHost_.processBlock(ewiMidiBuffer_)
    3. facade_.processBlock(left, right, numSamples, extInL/R, serumL/R, serumGain)
       └─ AudioGraph::processBlock(ts, events):
            SlotPlayer (9× Voice, timeRatio+semitones via StretchConform/Signalsmith, srRatio, pan/width Haas)
            AutoMix (updateFeatures + advanceGainRamp + kick sidechain Bass/Pad -4 dB)
            mixL/R + extIn + serum
            PingPongDelay (send par slot, feedback/wet/tone/drive)
            Warmth (drive 0 au boot) + MasterLimiter
    4. startupFadeLeft (80 ms) + outputGain (MAIN MIX 0..1.5) → left/right
    5. diagOutPeak_, currentOutputRmsLevel_ (VU)
  releaseResources() → transport.stop()
  timerCallback (30 Hz) : VU, morph delay, serum classification, scene energy, transitionStatus
```

**Fichiers clés :** `src/Main.cpp` (JUCEApplication, FileLogger `diag_*.log`, crash dump), `src/MainComponent.h/.cpp` (AudioAppComponent, ChangeListener pour device), `src/engine/EngineFacade.{h,cpp}` (pont UI↔moteur, 9 slots, import async, magic mix), `src/engine/AudioGraph.{h,cpp}`, `src/engine/SlotPlayer.{h,cpp}`, `src/engine/StretchConform.{h,cpp}`, `src/engine/fx/PingPongDelay.*`, `src/dsp/SerumHost.*` (VST3 générique).

### 2.2 Gestion du device

- `setAudioChannels(1,2)` au boot (1 in mono pour EWI/sax, 2 out stéréo).
- `deviceManager.addChangeListener(this)` → `changeListenerCallback` loggue `[AUDIO_DEVICE] prepareToPlay # / RESTART` avec `AudioDeviceSetup` (deviceName, typeName, sr, bufferSize, outputChannels mask).
- `openAudioSettings()` → `AudioDeviceSelectorComponent` (0 in min /1 max, 0 out min /2 max, WASAPI par défaut, ASIO si SDK présent `third_party/ASIO` + `-DJUCE_ASIO_SDK_PATH`).
- `prepareToPlay` loggue `activeOutMask`, `nCh`, `chIdx`. Diagnostique les restarts (prevDevice, prevSr, prevBuf).
- Burst protections : `inputGain 0.0` + `warmth drive 0.0` au boot, `startupFadeLeft 80 ms` (launch + device change), `serumUserGain 0.35 (-9 dB)`, limiter stéréo-couplé. Historique `fix/audio C2109`, `hotfix/burst`.

**Formats gérés :** WASAPI (fallback) / ASIO (Scarlett Solo, optionnel). Pas de JACK sous Windows. Pas de `juce_add_plugin`, uniquement `juce_add_gui_app` (`CMakeLists.txt` : `PRODUCT_NAME "SaxFX Live"`, `NEEDS_MIDI_INPUT TRUE`, `JUCE_PLUGINHOST_VST3=1` en host, pas en plugin).

### 2.3 Ce qui manque pour le DAW

- **Pas de cible plugin :** l'app n'est pas chargeable dans le DAW (pas de `AudioProcessor`, pas de `juce_add_plugin`).
- **Pas de virtual device :** `AudioDeviceManager` n'expose pas la sortie comme entrée virtuelle. Le DAW ne voit que les devices physiques (Scarlett).
- **Pas de loopback interne :** `getNextAudioBlock` écrit uniquement vers le device de sortie ; aucun tap vers un bus virtuel, un fichier, ou un socket.
- **Pas de sync DAW :** pas de MTC/MMC, pas de Link, pas de clock esclave. Le transport (`Transport` V2, BPM/swing) est interne, non esclave du DAW.
- **Pas de multi-client ASIO :** sous Windows, un device ASIO ne peut être ouvert que par un processus à la fois. Si SaxFX et le DAW utilisent tous deux la Scarlett en ASIO, conflit.

### 2.4 Workarounds utilisateur actuels (sans code)

- **Câble virtuel externe (VB-Audio Cable / VoiceMeeter / Virtual Audio Cable) :** configurer SaxFX `Output = Cable Input`, DAW `Input = Cable Output`. Fonctionne mais latence additionnelle, routing manuel, pas intégré.
- **WASAPI loopback (Windows) :** DAW en WASAPI shared mode → capture `Stereo Mix` / `What U Hear`. Dépend du driver Realtek, qualité variable.
- **ReWire/JACK NetJack :** non implémenté, lourd sous Windows.

---

## 3. Plan de dev recommandé (phases)

### Phase 0 — Documentation & garde-fous immédiats (0.5 j, pas de code DSP)

- **Livrable :** ce document + section `README.md` « Enregistrer dans le DAW » avec procédure câble virtuel (VB-Cable gratuit) + WASAPI loopback, testée sur Scarlett Solo.
- **Safeguard :** aucune modif audioThread, aucun risque de régression burst.
- **Test :** smoke manuel : SaxFX `Output = VB-Cable`, DAW `Input = VB-Cable` → enregistrement stéréo vérifié (peak, pas de drop).

### Phase 1 — Tap d'enregistrement interne (1–2 j, quick win)

**But :** bouton `● REC` dans l'app qui écrit `master_YYYYMMDD_HHMMSS.wav` (48 kHz/24-bit, stéréo) exactement comme `getNextAudioBlock` → fichier utilisable par glisser-déposer dans DAW. Ne nécessite pas que le DAW capte le flux temps-réel, mais couvre 80 % du besoin « je veux ce que j'entends ».

- **Design :** nouveau `src/engine/Recorder.h` (ring buffer lock-free SPSC, écriture sur thread dédié `juce::FileOutputStream` + `WavAudioFormat::createWriterFor`). `MainComponent::getNextAudioBlock` pousse `left/right` (post-limiter, post-outputGain) dans le ring. `prepareToPlay` alloue le ring (`maxBlockSize * 2 * 4 s`). `releaseResources` flush.
- **Garde-fous :** aucun I/O dans le callback (juste `push`), thread writer avec `waitable` + `cancel`, vérif `sampleRate`/`numChannels`, test `C2059` évité (pas de lambda anonyme dans struct).
- **Tests :** `SaxFXTests` : ring push/pop, overflow, writer 24-bit/16-bit fallback. Smoke : REC 10 s → fichier 48000 Hz/2 ch, durée exacte, pas de clic en `startupFade`.

### Phase 2 — Cible plugin VST3 (3–5 j, solution cœur)

**But :** SaxFX devient un plugin instrument/effet chargeable dans le DAW. Le DAW héberge le même moteur (SlotPlayer, SerumHost, delay) et l'enregistre nativement (piste audio, freeze, bounce).

- **Changements CMake :** ajouter `juce_add_plugin(SaxFXPlugin FORMATS VST3 Standalone ...)` partageant `src/engine/*`, `src/dsp/SerumHost`, `src/project/*`. `SaxFXLive` reste l'app standalone (même binaire via `Standalone` format). `PLUGIN_IS_SYNTH FALSE`, `IS_MIDI_EFFECT FALSE`, `NEEDS_MIDI_INPUT TRUE`, `NEEDS_MIDI_OUTPUT FALSE`.
- **AudioProcessor :** `SaxFXProcessor : public juce::AudioProcessor` wrapper autour de `EngineFacade` (même `prepareToPlay`, `processBlock`). `processBlock(AudioBuffer, MidiBuffer)` appelle `facade_.processBlock` avec `left/right` du DAW + `serumHost` + `ewiMidi` (MIDI du DAW routé vers slots). `getStateInformation`/`setStateInformation` ↔ `ProjectLoader` (`version 27` inchangé).
- **Garde-fous :** pas d'UI modale dans `processBlock`, pas de `ScopedLock` audioThread, `AudioProcessorValueTreeState` pour les params exposés (Main Mix, BPM). Test `pluginval` + scan Reaper/Ableton.
- **Tests :** `EngineTests` OfflineRender déterministe (déjà en place) + nouveau `test_plugin.cpp` (prepare/process 1 s, pas de fuite, `prepareStrechers` idempotent). Smoke : charge plugin dans Reaper, play 1 boucle, bounce → bit-identique à l'app standalone (nulltest).

### Phase 3 — Sync & routing avancé (optionnel, 2–3 j)

- **Ableton Link** (`third_party/link`) pour sync BPM/phase entre app standalone et DAW sans devenir plugin.
- **JACK (Windows via JackRouter) / ReWire** : exposer 10 canaux (8 slots + master) comme sorties séparées vers DAW (comme l'ancien projet stems mais temps-réel).
- **WASAPI loopback natif :** `AudioDeviceManager` supplémentaire en `loopback` (Windows 10+ `AUDCLNT_STREAMFLAGS_LOOPBACK`) pour ceux qui gardent l'app standalone.

---

## 4. Autocritique export v28

| Choix | Pourquoi ça a échoué | Leçon |
|-------|---------------------|-------|
| `resampleMono` linéaire | Change durée, pas de `StretchConform`, pas de `srRatio`, pas de `timeRatio` | Ne jamais réimplémenter le DSP hors moteur |
| `exportFaithful` via `EngineFacade` offline (snapshot `SceneData` isolé) | Patch Python a cassé les braces `MainComponent.cpp(90,210) C2059` → build PC fail `fe1df6d` | Éditer les fichiers par `edit_file` atomique, pas par `python replace` sur struct anonyme |
| 10 fichiers WAV (9 stems + master) + tail + normalize | Scope trop large, 4 étapes validées mais jamais de `renderOffline` réel | Scope `both` figé sans valider le nulltest master |
| Pas de `captureCurrentScene/syncV2Scene` | Snapshot isolé = divergence | Garde-fou audioThread/cancel/mutation respecté mais trop tard |

**Correctif :** retirer l'export, diffuser le flux temps-réel (plugin/tap) → une seule implémentation du moteur.

---

## 5. Safeguards (inchangés + nouveaux)

- **Audio thread :** aucun `new`/`delete`/`File I/O`/`Logger` dans `getNextAudioBlock`/`SlotPlayer::processBlock` (déjà respecté, à conserver pour Recorder ring).
- **Device :** `startupFadeLeft 80 ms` + `warmth 0.0` + `inputGain 0.0` (ne pas régresser).
- **Plugin :** `prepareStrechers` idempotent, `MixThread` arrêté dans `releaseResources` (évite `std::terminate` si `joinable`).
- **Projet :** format reste `v27` (pas de bump pour le DAW, le plugin lit `isGainManual`).
- **MIDI :** `MidiManager` déjà thread-safe (EWI CC→slot), à exposer comme `MidiEffect` si besoin.

---

## 6. Tests

- **Auto existants :** `bin/SaxFXTests.exe` (Catch2), `bin/EngineTests.exe` (OfflineRender déterministe, snapshot scène, morph delay).
- **Nouveaux (Phase 1) :** `test_recorder.cpp` (ring SPSC, writer 24/16 fallback, cancel).
- **Nouveaux (Phase 2) :** `test_plugin.cpp` + `pluginval` (lint VST3), scan Reaper/Ableton, nulltest `master.wav` (app vs plugin, même `max(trackBarCounts)*16` steps, tail 2 s).
- **Smoke manuel :** `FILES → Export Master...` retiré → vérifier qu'il n'apparaît plus ; `Audio Device Settings` → changer Scarlett ↔ WASAPI → `[AUDIO_DEVICE] RESTART` loggé sans burst.

---

## 7. Prochaines étapes proposées

1. Valider cet audit (tu confirmes Phase 0 + Phase 1 prioritaire).
2. Implémenter `Recorder` (Phase 1) en 1 PR `feat(record): tap master 48/24` (squelette `Recorder.h` + bouton REC, sans toucher `EngineFacade`).
3. Puis `juce_add_plugin` (Phase 2) en PR séparée `feat(plugin): VST3 Standalone` (partage `src/engine`).

*Annexe : l'export a été retiré de `arena/ec7c3968-dubproject` (`62ebc12` hard reset, push forcé `d958352…62ebc12`).*
