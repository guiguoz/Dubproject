# Plan — Unmute quantisé à la fin du cycle de scène

**Date :** 2026-12-06  
**Branche :** `fix/quantized-unmute-scene-cycle` (base `master a9d6f33`)  
**Composant :** `EngineFacade::setSlotMuted(..., quantized) → SlotPlayer → EventScheduler → TransitionEngine/SceneStore`  
**Demande :** quand je démute une piste en lecture, elle ne doit pas partir au clic (décalé) mais à la **fin du cycle de lecture de la scène** (frontière quantifiée, comme les changements de scène).

---

## 1. Audit existant

### 1.1 Code actuel
- **UI → façade :** `MainComponent::onMutedChanged` (L384) :
  ```cpp
  const bool quantize = !muted && facade_.isPlaying(); // unmute quantisé si playing
  facade_.setSlotMuted(slot, muted, quantize);
  // persiste muted dans editableSceneSlot(slot).muted + syncMirrorFrom
  ```
  `README` décrit l'ancien comportement : `unmute` attend le prochain `step 0` de la track — mais l'impl actuelle **ignore** `quantized` :
- **Façade :** `EngineFacade::setSlotMuted(slot, muted, /*quantized*/) noexcept` (L917) :
  ```cpp
  graph_.slotPlayer().setMuted(slot, muted); // immédiat, pas de scheduling
  ```
  Le param `quantized` est commenté `/*quantized*/`, jamais lu. Pas de `EventScheduler::push(Mute/Unmute)`.
- **SlotPlayer :** gère `EventType::Mute/Unmute` via `params_[slot].muted.store(...)` (L685-688) mais ces événements ne sont poussés que par `TransitionEngine` lors des **changements de scène** (`SceneTransitionPlan::muted` diff → `PlanEventType::MuteSet` à `boundary` = fin de cycle scène, L134/152). Le `AudioGraph::processBlock` exécute ces events via `EventScheduler::processBlock`.
- **Transition/séquenceur :** `Sequencer` quantifie les transitions scène à `fin du cycle le plus long` (max `trackBarCounts`, `SceneStore` cycle). `MainComponent` a déjà `consumeSceneEnd()` / `pendingScene` pour les navs scène. Ce mécanisme n'est **pas** réutilisé pour les mutes simples.

### 1.2 Problème utilisateur
- Clic `unmute` → `setMuted(false)` immédiat → `SlotPlayer` rejoue dès le bloc suivant, en milieu de mesure → déphasé vs la scène (kick décalé d'un 1/4, etc.).
- Attendu : `unmute` → armé, exécuté au **prochain `sceneEndFlag`** (fin du cycle scène courante), aligné avec tous les autres slots.
- Cas `mute` (passer à muted) : doit rester immédiat ? Demande ne mentionne que `unmute`. Par symétrie dub, on garde `mute` immédiat (cut) ou on le quantifie aussi si besoin — à trancher (proposition : `mute` immédiat, `unmute` quantisé, comme `README` historique).

### 1.3 Invariants touchés
- **RT :** `getNextAudioBlock` ne doit pas faire de `new`/`lock`.
- **Transitions :** ne pas casser `SceneTransitionPlan` qui utilise déjà `MuteSet` à la frontière.
- **Persistance :** `editableSceneSlot(slot).muted` est écrit immédiatement (syncMirror) pour que la scène suivante reflète l'état voulu, même si l'audio n'a pas encore basculé.

---

## 2. Plan de dev (1 feature, 3 paliers)

### Palier 0 — Doc (ce fichier)
Validé avant code.

### Palier 1 — Quantification unmute à la frontière scène (cœur)
**Fichier principal :** `EngineFacade::setSlotMuted` + `AudioGraph`/`Scheduler`.

- **Option A (retenue) — Réutiliser le scheduler existant :**
  1. Ajouter file d'attente `pendingUnmute_[kMaxSlots]` (ou `pendingMuteOps_[kMaxSlots]` = struct `{bool active; bool targetMuted;}`) dans `EngineFacade` (ou `AudioGraph`), atomique ou `std::atomic<uint8_t>` + `std::mutex` pour l'écriture message thread, lecture audio thread via `EventScheduler`.
  2. Dans `setSlotMuted(slot, muted, quantized)` :
     - si `!quantized || !isPlaying()` → `graph_.slotPlayer().setMuted(slot, muted)` immédiat (comportement actuel, pour `mute` et pour `unmute` à l'arrêt).
     - si `quantized && isPlaying() && !muted` → **ne pas** appeler `setMuted` immédiatement. Stocker `pendingUnmute[slot]=true`. Pousser un `EngineEvent{time = nextSceneBoundary(), type=Unmute, slot}` via `EventScheduler` (même calcul de `nextSceneBoundary` que `TransitionEngine` : `transport.samplePos + remainingSamplesInCycle`).
  3. **Calcul de `nextSceneBoundary()` :** réutiliser `EngineFacade::nextSceneBoundary()` ou `Sequencer::samplesUntilCycleEnd()` ou `SceneStore::currentCycleLenSamples()` (déjà utilisé pour `hasPendingTransition`). Si pas exposé, ajouter `int64_t EngineFacade::samplesUntilSceneEnd() const noexcept` qui interroge `sequencer_.samplesUntilCycleEnd(transport_)`.
  4. **Audio thread :** `AudioGraph::processBlock` appelle `scheduler.processBlock(blockStart, numSamples, cb)` qui dépile `Unmute` → `slotPlayer.setMuted(slot,false)`. Après exécution, `pendingUnmute[slot]=false` (message thread peut lire via `isSlotMuted` qui doit refléter l'état **audio** ou **pending** ? Voir garde-fou).
  5. **Fallback :** si une nav scène arrive avant la frontière d'unmute, la `MuteSet` de la `SceneTransitionPlan` pour ce slot doit **écraser** le pending (pas de double event). Donc `setSlotMuted` doit annuler `pendingUnmute[slot]` si la scène cible a déjà `muted` différent.

- **Option B (écartée) — Attendre `consumeSceneEnd` dans `MainComponent::timerCallback` :** plus simple mais timer à 30Hz = jitter ±33ms, pas sample-accurate. On garde sample-accurate via scheduler.

**Commit :** `fix(engine): unmute quantisé fin de cycle scène (EventScheduler)`

### Palier 2 — Feedback UI + cohérence muted
- **UI :** `StepSequencerPanel::setSlotMuted` doit afficher état **pending** distinct (ex: bouton mute clignote jaune ou `pendingUnmute` icon) jusqu'à la frontière. Ajouter `EngineFacade::hasPendingUnmute(slot)` + `MainComponent::timerCallback` → `stepSeqPanel_->setSlotPendingUnmute(slot, facade_.hasPendingUnmute(slot))`.
- **Lecture :** `isSlotMuted(slot)` retourne l'état **audio** (pas le pending) pour que `EngineTests` vérifient le timing. Le miroir `editableSceneSlot(slot).muted` reste l'état **cible** (voulu par l'utilisateur) pour la persistance — pas de changement.

**Commit :** `feat(ui): pending unmute halo + hasPendingUnmute`

### Palier 3 — Tests (obligatoire, vert à chaque palier)
- **Manuel :** `Load 4.saxfx` → play scène A (kick + hat) → mute slot 2 (kick) → unmute en milieu de cycle → vérifier que le kick ne repart qu'au **downbeat suivant du cycle le plus long** (pas au step 0 de sa propre track). Tester avec `barCounts` différents (ex: A=64, B=32) → après `A→B→unmute` le slot repart bien à `step 0` de `B` à `48`.
- **Automatisé (Catch2 `EngineTests`) :** nouveau `tests/engine/test_quantized_unmute.cpp` :
  1. `T-UNMUTE-1: unmute quantisé attend la frontière` — `setSlotMuted(slot,false,true)` en milieu de cycle → `isMuted==true` jusqu'à `blockStart == boundary`, puis `false` et sortie audio non nulle au bon offset.
  2. `T-UNMUTE-2: mute immédiat` — `setSlotMuted(slot,true,false)` → `isMuted==true` dès le bloc suivant.
  3. `T-UNMUTE-3: nav scène écrase pending` — `setSlotMuted` pending + `prepareDirectPlan(A→B)` où B a `muted=true` → pas de double Unmute à la frontière.
  4. `T-UNMUTE-4: unmute à l'arrêt immédiat` — `isPlaying()==false` → pas de quantification même si `quantized==true`.

---

## 3. Autocritique

| Choix passé | Pourquoi ça a échoué |
|-------------|---------------------|
| `quantized` ignoré (`/*quantized*/`) | intention `README` jamais branchée au scheduler — code mort, test manquant. |
| `README` disait `step 0 de la track` | trompeur : si tracks ont longueurs ≠ (A=64, B=32), step 0 de la track courte ≠ fin de cycle scène → dérive ressentie. La doc a figé un scope trop étroit. |
| `setSlotMuted` immédiat | simple mais casse le groove dub (unmute = instrument qui rentre, doit être sur le 1). |
| **Risque de ce plan :** ajouter une file `pendingUnmute` + `nextSceneBoundary()` duplique la logique de `TransitionEngine` (calcul de `remainingSamplesInCycle` avec swing). Si on recalcule mal, l'unmute tombe 1 sample trop tôt/tard → glitch. Mitigation : factoriser `samplesUntilSceneEnd()` unique, test `T-UNMUTE-1` avec `samplesUntilSceneEnd()` vs `TransitionEngine` sur 1000 cycles. |
| **Scope creep :** quantifier aussi le `mute` (cut) serait musicalement faux — le mute doit couper vite. On ne touche pas au `mute`. |

---

## 4. Garde-fous

- **RT :** `setSlotMuted(quantized)` ne fait que `store` + `scheduler.push` (capacité 256, lock-free). Pas de `new`/`delete`/`File I/O`/`Logger` dans `getNextAudioBlock` ni `SlotPlayer::processBlock`.
- **Persistance :** `editableSceneSlot(slot).muted = muted` reste immédiat (état cible) même si l'audio est pending — sinon un `save` juste après clic sauverait l'ancien état. `syncMirrorFrom` doit refléter la cible, pas l'audio.
- **Transitions :** si `hasPendingTransition()` (nav scène en cours), `setSlotMuted(quantized)` doit **s'aligner sur la même frontière** que la nav (pas une seconde frontière décalée). Donc `nextSceneBoundary()` doit être la même que celle de `prepareDirectPlan` (si pending, prendre `pendingBoundary`).
- **Thread :** `pendingUnmute_` écrit par message thread, lu par audio thread → `std::atomic<bool>` ou `std::atomic<uint8_t>` par slot, pas de `std::vector<bool>`.
- **Idempotence :** `setSlotMuted(slot, false, true)` appelé 2× avant frontière → 1 seul événement (pas de double push).
- **Format projet :** reste `v27`, pas de bump (muted déjà persisté).

---

## 5. Tests

- **Auto existants :** `bin/EngineTests.exe` (86/86 verts sur `master f94fd76` hors dette), `SaxFXTests` — `NULL1` bit-exact `0xa00f...` doit rester vert (unmute quantisé ne change rien en offline sans `isPlaying`).
- **Nouveaux (Palier 3) :** `test_quantized_unmute.cpp` (4 cas ci-dessus) + `catch_discover_tests` dans `tests/CMakeLists.txt`.
- **Smoke manuel :** `Load 4.saxfx` → play → mute slot 2 → unmute milieu de cycle → vérifier visuellement `playhead` du slot ne repart qu'à la fin du cycle (pas de son avant). `Recalage` et `Frontière` (147-156) doivent rester verts.

---

## 6. Prochaines étapes proposées

1. Valider ce plan (tu confirmes : `unmute` seul quantisé à **fin de cycle scène**, `mute` immédiat).
2. Implémenter Palier 1 en 1 PR `fix(engine): unmute quantisé fin de cycle` (EngineFacade + AudioGraph + tests `T-UNMUTE`).
3. Puis Palier 2 (UI halo) en PR séparée si besoin.

*Annexe : build actuel vert `master a9d6f33` (`bin/SaxFX Live.exe` + `REC` + `fix editor`).*
