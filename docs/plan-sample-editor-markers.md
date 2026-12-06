# Plan — Marqueurs IN/OUT éditeur sample (DX click)

**Date :** 2026-12-06  
**Branche :** `master` (`f94fd76` REC mergé) → prochaine `fix/sample-editor-markers`  
**Composant :** `src/ui/SampleEditorComponent.h` (fenêtre 720×300, `WaveformThreadPool` → `onEditPressed` → `DialogWindow`)  
**Objectif :** rendre les marqueurs jaune `IN` et rouge `OUT` cliquables sans viser au pixel, sans régresser le trim.

---

## 1. Audit existant

### 1.1 Code actuel
- `paint()` : waveform envelope 800 bins, centre line, puis 2 marqueurs :
  ```cpp
  sx = wb.getX() + sampleToX(startSample_); // sampleToX = sample/pcm.size * width
  g.drawVerticalLine(sx) + g.fillRect(sx-4, wb.getY(), 8,12) + drawText "IN"
  // idem ex pour OUT (sx-4/w=8/h=12, texte 8pt)
  ```
- `mouseDown()` :
  ```cpp
  if (!waveformBounds_.contains(e.getPosition())) return;
  mx = e.x - waveformBounds_.getX(); sx = sampleToX(startSample_); ex = ...
  distStart = |mx-sx|; distEnd = |mx-ex|;
  if (distStart <=8 && distStart <= distEnd) dragTarget_=1
  else if (distEnd <=8) dragTarget_=2 else 0
  ```
- `mouseDrag()` : `ratio = jlimit(0,1, mx/width)` → `sample = ratio*total` → `jlimit(0,end-1)` / `jlimit(start+1,total)` + `repaint()`
- `MainComponent::openSampleEditor()` : snapshot PCM déjà trimmé, `fileTrimOffset` en coords fichier, `onApply` fait `junlimited` + `reloadSlotPcm` + écrit `trimStart/trimEnd` sur tous les `Own` partageant `filePath`.

### 1.2 Problèmes mesurés
| Symptôme | Cause racine |
|----------|--------------|
| **Dur à cliquer** | hit zone = 8px rayon, handle visuel 8×12px — sous le seuil Fitts (~16px). Pas de zone élargie hors `waveformBounds` : `IN` à 0 ou `OUT` à fin = bord fenêtre, la moitié du hit est clipping hors `contains()` → miss si curseur 1px à côté. |
| **Pas de feedback** | pas de hover, pas de surbrillance, pas de `MouseCursor::LeftRightResizeCursor`. Utilisateur ne sait pas s'il est dessus avant drag. |
| **Pas de nudge clavier** | pas de `keyPressed` → impossible d'ajuster à 1 sample près sans drag pixel-perfect (1px ≈ `total/width` ≈ 60 samples sur un sample de 2s @44k). |
| **Chevauchement** | si `IN` et `OUT` proches (<16px), `distStart <= distEnd` choisit arbitrairement, pas de priorité visuelle ni de z-order. |
| **Accessibilité** | handle jaune 12px haut seulement en haut du waveform, pas au centre ni en bas — zone morte verticale. |

**Non-problèmes (à ne pas casser) :** conversion `sampleToX`/`ratio*total`, clamp `jlimit`, `updateInfoLabel()` (IN/OUT/dur en s), `timerCallback 30Hz` pour playhead, `onApply` coords fichier.

---

## 2. Plan de dev (par paliers, 1 commit/palier, vert à chaque fois)

### Palier 0 — Doc (ce fichier, 0.5h)
Livrable : `docs/plan-sample-editor-markers.md` + capture écran avant.

### Palier 1 — Hit zone élargie + handle visuel (1h, prioritaire)
- **Visuel :** handle 16×16px (au lieu de 8×12), forme triangle/poignée avec ombre, centrée verticalement sur `wb.getY()` + `wb.getBottom()` ? On garde en haut mais agrandit : `fillRect(sx-8, wb.getY()-2, 16,18)` + `drawVerticalLine` + texte `IN` décalé `sx-10`.
- **Hit :** `kHitRadius = 14.f` (au lieu de 8), test sur `mx` seul (horizontal) + test vertical élargi : `e.y` dans `[wb.getY()-8, wb.getBottom()+8]` pour ne pas rejeter un clic juste au-dessus. Supprimer le `waveformBounds_.contains(e.getPosition())` bloquant les bords → remplacer par `wb.expanded(8,8).contains()` ou test horizontal seul.
- **Bords :** clamp `sx` visuel à `[wb.getX(), wb.getRight()-1]` mais hit reste testé sur `sampleToX` réel (même à 0, on peut grab à 7px à gauche du bord).
- **Priorité chevauchement :** si `|IN-OUT| < 2*kHitRadius`, favoriser le plus proche **et** afficher un halo distinct (2px outline blanc) sur le gagnant au `mouseMove`.

**Commit :** `fix(editor): hit zone 14px + handle 16px, bords non clippés`

### Palier 2 — Hover feedback + curseur (0.5h)
- `mouseMove()` → calcule `hoverTarget_` (1/2/0) avec même logique `kHitRadius`, `setMouseCursor(LeftRightResizeCursor)` si hover, `repaint()` pour halo.
- `paint()` : si `hoverTarget_==1` → handle jaune + `withAlpha(0.3)` fond + outline blanc 1px ; idem rouge.
- `mouseDown()` : si `dragTarget_==0` mais `hoverTarget_!=0` → prendre `hoverTarget_` (évite le cas où on relâche hors `waveformBounds`).

**Commit :** `fix(editor): hover + resize cursor`

### Palier 3 — Nudge clavier + snap (1h, optionnel mais demandé)
- `keyPressed()` : `Left/Right` → `±1` sample (`+/- Shift = ±10`, `Ctrl = ±100`), `Home/End` → `0/total`. Appelé seulement si `hasKeyboardFocus(true)` → `setWantsKeyboardFocus(true)` dans ctor.
- `mouseDrag()` : ajout `snap` optionnel `Shift` = quantize à `blockSize` (ou 1% du total) — pas obligatoire V1.
- Garde le `jlimit` existant (`start < end`, `end > start`).

**Commit :** `feat(editor): nudge clavier 1/10/100 samples`

### Palier 4 — Tests (0.5h)
- **Manuel :** checklist (IN à 0 cliquable à 5px hors bord, OUT à fin idem, hover halo, drag fluide 30Hz, IN<OUT invariant, Apply → `trimStart/trimEnd` coords fichier vérifiés dans `4.saxfx`).
- **Automatisé :** nouveau `tests/test_sample_editor.cpp` (Catch2, sans JUCE) : teste `sampleToX` inverse, `jlimit` clamp, hit test pure fonction `hitTest(mx, sx, ex, radius)` → 1/2/0. Pas besoin de simuler `MouseEvent`.

---

## 3. Autocritique

| Choix passé | Pourquoi ça échoue / risque |
|-------------|------------------------------|
| `8px` hit + `contains(waveformBounds)` | Fitts law violée, bords inatteignables — pas testé avec sample court (zone <16px) |
| Pas de hover | pas de affordance, utilisateur pense que c'est une ligne décorative |
| `mouseDown` seul, pas de `mouseMove` | pas de prévisualisation, pas de cursor hint |
| Pas de clavier | handi pour précision sample-accurate, surtout sur écran tactile/pad |
| **Risque de ce plan** : handle 16px peut masquer le waveform si sample très court — atténué par transparence + outline, mais à vérifier sur sample <100ms. |
| **Scope creep** : ajouter snap/quantize trop tôt complexifie `mouseDrag` (déjà 6 lignes) — on le met en palier 3 optionnel, pas bloquant. |

---

## 4. Garde-fous (inchangés + nouveaux)

- **Audio thread :** aucun — `SampleEditorComponent` est message thread uniquement, pas d'impact `getNextAudioBlock`. Ne pas y ajouter de `facade_.` direct hors `onApply`.
- **Trim coords fichier :** ne pas toucher `fileTrimOffset + s/e` dans `MainComponent::onApply` — les tests `WAVEFORM-5/6/7` vérifient `assetIdFor` (même path + même trim = même id). Régression = ghost steps.
- **Invariants :** `0 <= start < end <= total`, `end-start >=1`, `sampleToX` monotone, pas d'alloc dans `paint()` (envelope pré-calculée 800 bins, pas de `new`).
- **Device :** pas de changement `prepareToPlay`/`releaseResources`.
- **Format projet :** reste `v27` (trim déjà `isGainManual`), pas de bump pour l'éditeur.
- **Focus :** `setWantsKeyboardFocus(true)` ne vole pas le focus global (seulement quand la fenêtre est ouverte).
- **Performance :** `repaint()` déjà à 30Hz, pas de `repaint(waveformBounds)` partiel inutile.

---

## 5. Tests

- **Auto existants :** `bin/SaxFXTests.exe` (Catch2) — `WAVEFORM-3/5/6/7/8` doivent rester verts (computeEnvelope, assetIdFor). `bin/EngineTests.exe` — `NULL1` bit-exact `0xa00f...` inchangé.
- **Nouveaux (Palier 4) :** `test_sample_editor.cpp` — `hitTest` 1/2/0, bords 0/total, chevauchement <28px, clamp start<end. Smoke : ouvrir éditeur sur `4.saxfx` slot 0 (sample long) et slot 3 (court), drag IN à 5px du bord → `infoLabel` affiche `0 spl` → Apply → re-open → `IN` reste à 0.
- **Smoke manuel :** `FILES → Load 4.saxfx → [ED] slot 0 → hover IN (halo jaune + ↔) → drag à 20% → IN/OUT mis à jour → Apply → vérifier waveform tronquée → Undo via Cancel → pas de changement.

---

## 6. Prochaines étapes proposées

1. Valider ce plan (tu confirmes Palier 1 prioritaire, Palier 3 optionnel).
2. Implémenter Palier 1 en 1 PR `fix(editor): hit zone 14px + handle 16px` (squelette `SampleEditorComponent.h` seul, sans toucher `MainComponent`).
3. Puis Palier 2/3 en PR séparée `feat(editor): hover + nudge`.

*Annexe : build actuel vert `master f94fd76` (`bin/SaxFX Live.exe` 6.3M + `REC` post-limiter).*
