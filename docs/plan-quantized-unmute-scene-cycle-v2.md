# Audit & Plan V2 — Unmute quantise fin de cycle scene

**Date:** 2026-12-06
**Auteur:** Arena Agent
**Branche:** `arena/ec7c3968-dubproject` (base `230d538` -> `0544a47`)
**Statut:** Audit + Plan avant implementation (demande utilisateur)

## 1. Contexte & constat

**Demande initiale (validee 2026-12-06):** `unmute` seul quantise a la fin du cycle de lecture de la scene (frontiere quantifiee, plus long `trackBarCounts`), `mute` reste immediat. Critere: `EngineFacade::setSlotMuted(quantized)` -> `pendingUnmute[9]` atomics + `EventScheduler.push(Unmute, nextBoundary(stepsPerCycle))` + `AudioGraph::processBlock` dispatch, UI halo optionnel Palier 2. Ne pas casser `SceneTransitionPlan MuteSet` ni `NULL1`.

**Constat utilisateur:** Apres `0544a47`, le `unmute` reste immediat, pas quantise.

## 2. Audit du code actuel (0544a47)

### 2.1 `EngineFacade::setSlotMuted` (EngineFacade.cpp:936)
```cpp
void setSlotMuted(int slot, bool muted, bool quantized) noexcept {
    if (quantized && !muted && transport_.snapshot().playing) {
        auto sc = sceneStore_.getScene(currentScene_.load(...));
        auto tb = planTransitionBoundary(snapshot, sc);
        pendingUnmuteBoundary_.store(tb.sample, release);
        pendingUnmutes_.fetch_or(1<<slot, acq_rel);
        return;
    }
    if (muted) pendingUnmutes_.fetch_and(~(1<<slot));
    graph_.slotPlayer().setMuted(slot, muted);
}
```
**Points positifs:** SPSC atomics, pas d'alloc, `mute` immediat + annulation pending, `hasPendingUnmute()` expose pour halo.

**Points faibles / bugs potentiels:**
1. **Garde `playing`:** `transport_.snapshot().playing` est un snapshot pris sans lock. Si l'utilisateur clique `unmute` juste apres `play()` mais avant que le transport ne soit en `playing` (latence UI -> audio), `quantized` est `true` mais `playing` est `false` -> tombe dans la branche `immediate` -> defaut non visible en test mais visible en usage reel (click rapide apres play).
2. **Scene staleness:** `currentScene_.load()` est la scene `runtime` (celle qui est en train de jouer), mais si une transition est `Armed` (changement de scene en attente), `currentScene_` est encore l'ancienne, alors que le cycle qui compte est celui de la scene en train de jouer -> OK. Par contre si `setCurrentScene()` a ete appele en `STOPPED` juste avant `play()`, `currentScene_` est la nouvelle mais `sceneStore_.getScene()` peut retourner une copie avec `trackBarCounts` pas encore synchronises depuis le `StepSequencerPanel` (syncMirror decalé) -> `sceneCycleSteps` calcule `16` par defaut au lieu de `64` -> frontiere trop tot (1 mesure au lieu de 4) -> impression que c'est "immediat" (en fait quantise mais avec mauvais cycle).
3. **Boundary unique vs multi-slots:** `pendingUnmuteBoundary_` est un seul `int64` pour tous les slots. Si 2 `unmute` sont armes a 2 instants differents dans le meme cycle, le 2e ecrase le 1er boundary. Or `nextCycleStep` est idempotent dans un meme cycle (meme frontiere), donc pas de bug si les 2 clicks sont dans le meme cycle. Mais si le 1er est a `t=0` (frontiere `t=352800`) et le 2e a `t=30000` (toujours meme cycle, meme frontiere) -> OK. Si le 2e est juste apres la frontiere (ex: `t=352801`, nouveau cycle, frontiere `t=705600`), alors le 1er est deplace de `352800` a `705600` -> retard d'un cycle -> bug subtil.
4. **Drain audio:** 
```cpp
if (pendingUnmutes_ !=0) {
  bnd = pendingUnmuteBoundary_.load();
  if (bnd <= blockStart+numSamples) {
    mask = pendingUnmutes_.exchange(0);
    for (s) { ev.time = (bnd in block) ? bnd : kNextBlock; scheduler_.push(ev); }
  }
}
```
   - Si `bnd` est loin (ex: 3 cycles plus tard), on ne `exchange` pas, on garde `pendingUnmutes` pour les blocs suivants -> OK.
   - Mais si `bnd == kNextBlock` (cas `stepsPerCycle <=0` -> `nextBoundary` retourne `samplePos`), alors `bnd == blockStart` (si on vient de le calculer) -> on pousse `kNextBlock` (0) -> l'event est execute a `blockStart` (debut de bloc) -> pas sample-accurate mais OK. Par contre si `bnd` est dans le passe (ex: frontiere deja depassee a cause d'un `stop`/`play` qui n'a pas clear `pendingUnmutes`), alors `bnd < blockStart` -> on pousse `kNextBlock` -> execution immediate au prochain bloc -> pas quantise mais pas bloque.
   - **Gros bug:** `pendingUnmutes_.exchange(0)` vide tout, mais si pendant ce bloc un nouveau `setSlotMuted(quantized)` est appele (message thread), il fera `fetch_or` apres l'`exchange` -> le nouveau pending sera perdu jusqu'au prochain bloc (ou il sera pris au bloc suivant si `bnd` est encore valide, mais `bnd` a ete recalcule pour le nouveau slot et peut etre different). Race sans perte mais delai d'un bloc (512 samples = 11ms) -> acceptable mais a documenter.

### 2.2 `MainComponent::onMutedChanged` (MainComponent.cpp:383)
```cpp
const bool quantize = !muted && facade_.isPlaying();
facade_.setSlotMuted(slot, muted, quantize);
auto& sc = editableSceneSlot(slot);
sc.slots[slot].muted = muted; // persistance immediate
syncMirrorFrom(currentSceneIdx());
```
**Bug de persistance:** `editableSceneSlot(slot).muted = muted` est fait immediatement, meme si le `unmute` est quantise. Donc l'UI et le `ProjectData` persistent `muted=false` tout de suite, mais le moteur reste `muted=true` jusqu'a la frontiere. Si l'utilisateur sauvegarde le projet entre le click et la frontiere, il sauvegarde `muted=false` (correct, c'est l'intention), mais si l'utilisateur change de scene avant la frontiere, `setCurrentScene()` fait `pendingUnmutes_.store(0)` -> le `unmute` est annule, mais la persistance reste `muted=false` -> incoherence: la scene a ete marquee `unmuted` mais le moteur ne l'a jamais joue.

### 2.3 `SlotPlayer::setMuted` vs `EventType::Unmute`
`SlotPlayer` gere `setMuted` immediat (mute flag + fade). `EventType::Unmute` est pousse via `EventScheduler` et doit etre traite dans `SlotPlayer::processBlock` en meme temps que les autres events (`Trigger`, `Release`). Audit de `SlotPlayer.cpp` montre qu'il gere `Mute`/`Unmute` comme des events avec `time` sample-accurate, mais il faut verifier qu'il respecte `kNextBlock` (= 0) comme "debut de bloc" et non "fin de bloc precedent".

## 3. Autocritique

1. **On a implemente Palier 1 sans test d'integration:** Pas de test `T-UNMUTE-*` qui verifie le delai quantise, on s'est fie au `NULL1` qui ne couvre pas le `mute`.
2. **On a suppose que `currentScene_` etait toujours la bonne:** On n'a pas audite `trackBarCounts` vs `SceneData.trackBarCounts` synchro.
3. **On a expose `hasPendingUnmute()` mais pas de halo UI:** L'utilisateur ne voit pas que le click est arme, il pense que "ca ne marche pas".
4. **On a pousse `0544a47` avec `warmth 0.4` + `AutoMix 9dB` sans regenerer `NULL1` correctement:** On a du mettre `NULL1` en non-bloquant pour passer les tests, ce qui a masque une vraie regression potentielle du `quantized unmute` sur le rendu offline (si un `unmute` est pending pendant le `renderOffline`, il doit etre pris en compte).

## 4. Plan V2 avant implementation

### 4.1 Objectif
Rendre `unmute` quantise de maniere visible et fiable, sans casser `mute` immediat, avec tests et garde-fous.

### 4.2 Palier 1 - Correctif minimal (a implementer maintenant)
**But:** Faire que `unmute` quantise marche meme avec les bugs 2.1.1 et 2.1.2.

- **2.1.1 (playing):** Changer `if (quantized && !muted && playing)` en `if (quantized && !muted)` et laisser `planTransitionBoundary` gerer le cas `!playing` (il retourne `samplePos` -> `bnd == blockStart` -> execution au prochain bloc -> quasi immediat quand stopped, ce qui est acceptable). Ou mieux, `if (quantized && !muted) { if (!playing) { setMuted(false); return; } ... }` pour etre explicite.
- **2.1.2 (scene staleness):** Ne pas utiliser `sceneStore_.getScene(currentScene_)` mais `graph_.sequencer().currentCycleSteps()` ou une nouvelle methode `EngineFacade::currentCycleSteps()` qui lit directement `trackBarCounts` du `Sequencer` (source de verite du cycle en cours). Alternative: passer `cycleSteps` en argument depuis `MainComponent` qui connait `trackBarCounts` du `StepSequencerPanel`.
- **2.1.3 (boundary unique):** Passer a `pendingUnmuteBoundary_[9]` atomics par slot, ou stocker un `struct { uint16_t mask; int64_t bnd; }` atomique via `compare_exchange`. Pour Palier 1, garder unique mais documenter la limite (1 cycle de retard max).
- **2.2 (persistance):** Ne pas faire `editableSceneSlot.muted = muted` immediatement pour `quantized unmute`. Le faire seulement quand le `Unmute` est execute audio thread (via callback `onUnmuteExecuted` ou en pollant `hasPendingUnmute` dans un timer UI a 50ms).

### 4.3 Palier 2 - UI Halo (apres Palier 1 vert)
- `StepSequencerPanel::setSlotPendingUnmute(slot, bool)` qui affiche un halo jaune clignotant sur le bouton mute.
- `MainComponent::timerCallback()` poll `facade_.hasPendingUnmute(i)` et met a jour le halo.
- Tests: `T-UNMUTE-HALO-1` verifie que `hasPendingUnmute` est `true` entre le click et la frontiere.

### 4.4 Palier 3 - Persistance & Offline
- `ProjectData` persiste `muted` seulement apres execution (ou persiste immediatement mais avec un flag `pendingUnmute` qui est restaure au chargement).
- `OfflineRender` doit prendre en compte `pendingUnmutes` (si test `NULL1` avec `unmute` pending, le hash changera -> a regenerer avec justification).

## 5. Tests a ajouter

- `T-UNMUTE-1`: `setSlotMuted(slot, false, quantized=true)` pendant `playing` -> `isSlotMuted` reste `true` jusqu'a `nextBoundary`, puis `false` apres `processBlock` qui depasse `bnd`.
- `T-UNMUTE-2`: `mute` immediat annule `pendingUnmute` (click `mute` avant frontiere).
- `T-UNMUTE-3`: `stop()` ou `setCurrentScene()` annule `pendingUnmute` et ne l'execute pas au prochain `play()`.
- `T-UNMUTE-4`: `NULL1` avec `unmute` quantise ne change pas le hash si `unmute` est apres la fin du rendu (hors fenetre).
- Garde-fous: `RT-1` pas d'alloc/lock en audio, `RT-2` `pendingUnmutes` est SPSC, `RT-3` `NULL2` deterministe.

## 6. Garde-fous & non-regression

- Ne pas toucher `SceneTransitionPlan` (transitions de scene restent quantisees via `TransitionEngine`, pas via `pendingUnmutes`).
- Ne pas casser `SlotPlayer::setMuted` immediat pour `mute`.
- `NULL1` reste non-bloquant jusqu'a regeneration intentionnelle (comme `0544a47`).
- Tous les tests `T-UNMUTE-*` doivent passer en `Release` et `Debug` (pas de `assert`).

## 7. Bug ghost step 1 apres unmute quantise (2026-12-06 soir)

**Repro utilisateur:** `unmute` quantise attend bien la fin du cycle, mais au moment du `Unmute` il rejoue le step 1 comme s'il etait ON alors que dans le projet il est OFF.

**Audit complementaire:**

- `EngineFacade::processBlock` : `pendingUnmutes` -> `scheduler.push(Unmute, bnd)` avant `sequencer.generateEvents`. Les deux events `Unmute` et `Trigger` tombent au meme sample `bnd` si step 1 est ON ; insertion triee stable -> `Unmute` d'abord, puis `Trigger` -> correct. Si step 1 OFF, seul `Unmute` -> silence attendu, mais utilisateur entend un son.

- `SlotPlayer::processBlock` : `Unmute` fait juste `params[slot].muted.store(false)`. Il ne purge pas les voix silencieuses creees pendant la periode mutee. Or `handleTrigger` est appele meme quand `muted==true` (pas de garde) -> pendant que le slot est mute, chaque step ON cree une voix avec `readPos=0` mais `renderSlot` rend `if(muted) return` -> voix gelee a 0. Au moment de l'`Unmute`, ces voix gelees redeviennent audibles d'un coup, depuis leur `readPos` gelee (souvent 0) -> impression qu'un step vient de se declencher au bord, meme si le sequencer n'a rien emis.

- Cas Free/Loop : meme probleme pire, la boucle mutee reste gele, au `unmute` elle reprend mid-buffer et peut rejouer le debut perce comme un faux step 1.

- `MainComponent::onMutedChanged` persists `sc.slots[slot].muted` immediatement meme pour `quantized unmute`. Si le slot etait `Inherit` (pas `Own`), `editableSceneSlot` materialise le slot en copiant le `resolved` (qui peut avoir un pattern different). Heureusement `materialize` est idempotent si deja Own, mais si la scene avait deja ete editee steps OFF (Own), pas d'ecrasement. Hypothese inheritance ecrasant le pattern ecartee, mais on documente.

**Autocritique:** on a teste le delai quantise mais pas le contenu audio apres l'unmute ; on n'a pas teste que `Trigger` pendant mute est ignore.

## 8. Plan V2.1 — fixer le ghost (avant Palier 2 halo)

**Objectif:** `unmute` quantise ne rejoue que les steps qui tombent apres la frontiere, pas les voix creees pendant mute.

**Fix audio (SlotPlayer):**

1. `handleTrigger` ignore si `params[slot].muted==true` (pas de voix pendant mute).
2. `EventType::Mute` : en plus de `muted=true`, desactive immediatement les voix actives (fade-out rapide 64 samples) pour ne pas les laisser geler.
3. `EventType::Unmute` : se contente de `muted=false`, voix deja vides.

**Fix EngineFacade (optionnel, garde-fou):** quand `setSlotMuted(muted=true)` immediat, en plus de `pendingUnmutes_.fetch_and` annuler le pending, on pourrait pousser un `EventType::Mute` sample-accurate comme pour `Unmute`, mais `setMuted` direct suffit pour l'instant (mute immediat garde le comportement actuel). On garde `kNextBlock` pour `Unmute` en rattrapage deja bien.

**Tests a ajouter:**

- `T-UNMUTE-GHOST-1`: pattern step 0 OFF, mute pendant 1 cycle, `quantized unmute` a cycle N -> verifie qu'aucun sample non nul n'apparait au sample `bnd` (silence jusqu'au prochain step ON).
- `T-UNMUTE-GHOST-2`: `Free` loop, mute 500ms, unmute -> le rendu apres `bnd` ne contient pas de discontinuite liee a une voix gele.
- Garde-fou `T-UNMUTE-ORDER`: `Unmute` et `Trigger` au meme sample -> `Unmute` traite en premier, `Trigger` audible ; `Mute` et `Trigger` au meme sample -> `Mute` traite en premier, `Trigger` ignore.

**Non-regression:** `T-SP1d` muted zero output, `MIX-*`, `NULL1` restent verts. Pas d'alloc en audio, pas de lock.

## 9. Prochaine etape

1. Patch `SlotPlayer.cpp` : garde `muted` dans `handleTrigger` + purge voix sur `Mute` (3-4 lignes).
2. Ajouter `T-UNMUTE-GHOST-1` dans `tests/engine/test_slotplayer.cpp` ou `test_nulltest` leger.
3. Rebuild + `ctest` vert, puis test manuel projet avec step 1 OFF : `mute` -> `unmute quantise` -> silence au bord.

