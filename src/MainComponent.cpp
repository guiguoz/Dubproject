#include "MainComponent.h"

#include "engine/SceneEnergy.h"
#include "project/SceneConversions.h"

#include <cmath>
#include <memory>

//==============================================================================
MainComponent::MainComponent()
{
    // Step 2: apply SAX-OS neon LookAndFeel if available
    saxOsLookAndFeel_ = std::make_unique<ui::SaxOsLookAndFeel>();
    if (saxOsLookAndFeel_)
        setLookAndFeel(saxOsLookAndFeel_.get());

    // Charger le logo depuis les ressources embarquées
    logoImage_ = juce::ImageCache::getFromMemory(
        BinaryData::app_icon_png, BinaryData::app_icon_pngSize);


    // ── Status / info labels ──────────────────────────────────────────────────
    infoLabel_.setJustificationType(juce::Justification::centred);
    infoLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(9.5f)));
    infoLabel_.setColour(juce::Label::textColourId, juce::Colours::grey);
    addAndMakeVisible(infoLabel_);

    // ── Main mix slider (output gain) ─────────────────────────────────────────
    mainMixSlider_.setSliderStyle(juce::Slider::LinearVertical);
    mainMixSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    mainMixSlider_.setRange(0.0, 1.5, 0.01);
    mainMixSlider_.setValue(1.0, juce::dontSendNotification);
    mainMixSlider_.onValueChange = [this]
    {
        outputGain_.store(static_cast<float>(mainMixSlider_.getValue()),
                          std::memory_order_relaxed);
    };
    addAndMakeVisible(mainMixSlider_);

    mainMixLabel_.setText("MAIN MIX", juce::dontSendNotification);
    mainMixLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(9.5f).withStyle("Bold")));
    mainMixLabel_.setJustificationType(juce::Justification::centred);
    mainMixLabel_.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible(mainMixLabel_);

    // ── Step Sequencer label ──────────────────────────────────────────────────
    samplerLabel_.setText("RHYTHM MATRIX", juce::dontSendNotification);
    samplerLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(10.0f).withStyle("Bold")));
    samplerLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFFE5E2E3).withAlpha(0.85f));
    addAndMakeVisible(samplerLabel_);

    // ── Sidebar lower: scene navigation ───────────────────────────────────────
    // No explicit colour override → SaxOsLookAndFeel handles styling uniformly
    auto styleSideBtn = [](juce::TextButton& b, const juce::String& text)
    {
        b.setButtonText(text);
    };

    styleSideBtn(sceneUpBtn_,    juce::CharPointer_UTF8("\xe2\x96\xb2"));  // ▲
    styleSideBtn(sceneDownBtn_,  juce::CharPointer_UTF8("\xe2\x96\xbc"));  // ▼
    styleSideBtn(sceneResetBtn_,      "RST SCN");
    styleSideBtn(sceneTrackResetBtn_, "RST TRK");
    sceneResetBtn_     .setTooltip("Vide les patterns de cette scene - les scenes suivantes heritent du silence (samples conserves)");
    sceneTrackResetBtn_.setTooltip("Vide patterns et samples - se propage aux scenes suivantes");
    styleSideBtn(sceneCopyBtn_,       "COPY");

    sceneUpBtn_  .onClick = [this] { navigateScene(-1); };
    sceneDownBtn_.onClick = [this] { navigateScene(+1); };
    sceneCopyBtn_.onClick = [this] { copyCurrentSceneToNext(); };

    sceneResetBtn_.onClick = [this]
    {
        juce::AlertWindow::showOkCancelBox(
            juce::AlertWindow::WarningIcon,
            "Reset Scene",
            "Effacer les patterns de la scene " + juce::String(facade_.currentSceneIdx() + 1) + " ?\n"
            "(les samples restent charges)",
            "Reset", "Annuler", nullptr,
            juce::ModalCallbackFunction::create([this](int result)
            {
                if (result == 1) resetCurrentScene();
            }));
    };

    sceneTrackResetBtn_.onClick = [this]
    {
        juce::AlertWindow::showOkCancelBox(
            juce::AlertWindow::WarningIcon,
            "Full Reset",
            "Effacer patterns ET samples de la scene " + juce::String(facade_.currentSceneIdx() + 1) + " ?\n"
            "Cette action est irreversible.",
            "Reset complet", "Annuler", nullptr,
            juce::ModalCallbackFunction::create([this](int result)
            {
                if (result == 1) resetCurrentSceneFull();
            }));
    };

    sceneNumLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(13.f).withStyle("Bold")));
    sceneNumLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFFFFCC44));
    sceneNumLabel_.setJustificationType(juce::Justification::centred);

    addAndMakeVisible(sceneUpBtn_);
    addAndMakeVisible(sceneNumLabel_);
    addAndMakeVisible(sceneDownBtn_);
    addAndMakeVisible(transitionStatusBar_);
    addAndMakeVisible(sceneResetBtn_);
    addAndMakeVisible(sceneTrackResetBtn_);
    addAndMakeVisible(sceneCopyBtn_);
    updateSceneLabel();

    // Initialize StepSequencerPanel early — lambdas below dereference it.
    stepSeqPanel_ = std::make_unique<ui::StepSequencerPanel>(&facade_);
    addAndMakeVisible(stepSeqPanel_.get());

    // ── Sidebar lower: transport (▶/■, TAP, BPM, ⚡) ─────────────────────────
    sidebarPlayBtn_.setButtonText(juce::CharPointer_UTF8("\xe2\x96\xb6"));  // ▶
    // Keep accent-green text for semantic play identity, LAF handles background
    sidebarPlayBtn_.setColour(juce::TextButton::textColourOffId, ui::SaxFXColours::aiBadge);
    sidebarPlayBtn_.setColour(juce::TextButton::textColourOnId,  ui::SaxFXColours::aiBadge);
    sidebarPlayBtn_.onClick = [this] { stepSeqPanel_->triggerPlay(); };

    recBtn_.setButtonText(juce::CharPointer_UTF8("\xe2\x97\x8f REC")); // ● REC
    recBtn_.setColour(juce::TextButton::textColourOffId, juce::Colour(0xFFFF4444));
    recBtn_.setClickingTogglesState(true);
    recBtn_.onClick = [this] { toggleRecording(); };
    addAndMakeVisible(recBtn_);

    sidebarTapBtn_.setButtonText("TAP TEMPO");
    // LAF background, accent text to indicate tempo function
    sidebarTapBtn_.setColour(juce::TextButton::textColourOffId, ui::SaxFXColours::aiBadge);
    sidebarTapBtn_.onClick = [this] { stepSeqPanel_->triggerTap(); };

    sidebarBpmLabel_.setText("120.00", juce::dontSendNotification);
    sidebarBpmLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(34.f).withStyle("Bold")));
    sidebarBpmLabel_.setColour(juce::Label::textColourId, juce::Colour(0xFFE5E2E3));
    sidebarBpmLabel_.setJustificationType(juce::Justification::centred);
    sidebarBpmLabel_.setEditable(false, true, false);
    sidebarBpmLabel_.onEditorHide = [this]
    {
        const juce::String raw = sidebarBpmLabel_.getText().retainCharacters("0123456789.");
        const float bpm = raw.getFloatValue();
        if (bpm >= 40.f && bpm <= 240.f)
        {
            facade_.setBpm(bpm);
            serumHost_.setBpm(bpm);
            stepSeqPanel_->setBpm(bpm);
            updateSidebarBpm(bpm);
        }
        else
        {
            updateSidebarBpm(stepSeqPanel_->getBpm());
        }
    };

    addAndMakeVisible(sidebarPlayBtn_);
    addAndMakeVisible(sidebarTapBtn_);
    addAndMakeVisible(sidebarBpmLabel_);
    addAndMakeVisible(aiCloud_);

    // ── EWI Synth section ─────────────────────────────────────────────────────
    styleSideBtn(serumLoadBtn_, "SERUM");
    styleSideBtn(serumShowUiBtn_, "SHOW");
    serumShowUiBtn_.onClick = [this] { openSerumEditor(); };
    addAndMakeVisible(serumShowUiBtn_);

    serumLoadBtn_.onClick = [this]
    {
        static const juce::String kSerumPath {
            "C:\\Program Files\\Common Files\\VST3\\Serum2.vst3\\Contents\\x86_64-win\\Serum2.vst3"
        };
        loadSerumPlugin(kSerumPath);
    };
    addAndMakeVisible(serumLoadBtn_);


    serumStatusLabel_.setText("not loaded", juce::dontSendNotification);
    serumStatusLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(9.f)));
    serumStatusLabel_.setColour(juce::Label::textColourId,
                                juce::Colour(0xFF888888));
    serumStatusLabel_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(serumStatusLabel_);

    ewiDeviceEditor_.setText("EWI");
    ewiDeviceEditor_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.f)));
    ewiDeviceEditor_.setColour(juce::TextEditor::textColourId,
                               juce::Colour(0xFFE5E2E3));
    ewiDeviceEditor_.setColour(juce::TextEditor::backgroundColourId,
                               juce::Colour(0xFF2A2A2A));
    ewiDeviceEditor_.setColour(juce::TextEditor::outlineColourId,
                               ui::SaxFXColours::neonCyan);
    ewiDeviceEditor_.onReturnKey = [this]
        { midiManager_.setEwiDeviceName(ewiDeviceEditor_.getText()); };
    ewiDeviceEditor_.onFocusLost = [this]
        { midiManager_.setEwiDeviceName(ewiDeviceEditor_.getText()); };
    addAndMakeVisible(ewiDeviceEditor_);

    // ── MIDI Learn panel ──────────────────────────────────────────────────────
    midiLearnBindings_.resize(midi::kNumTargets);
    for (int i = 0; i < midi::kNumTargets; ++i)
        midiLearnBindings_[static_cast<std::size_t>(i)].target =
            static_cast<midi::MappingTarget>(i);

    for (int i = 0; i < midi::kNumTargets; ++i)
    {
        const std::size_t si = static_cast<std::size_t>(i);
        const auto t = static_cast<midi::MappingTarget>(i);

        mlTargetLabels_[si].setText(midi::mappingTargetName(t), juce::dontSendNotification);
        mlTargetLabels_[si].setFont(juce::Font(juce::FontOptions{}.withHeight(10.f)));
        mlTargetLabels_[si].setColour(juce::Label::textColourId, juce::Colours::lightgrey);
        midiLearnPanel_.addAndMakeVisible(mlTargetLabels_[si]);

        mlCcLabels_[si].setText("--", juce::dontSendNotification);
        mlCcLabels_[si].setFont(juce::Font(juce::FontOptions{}.withHeight(10.f)));
        mlCcLabels_[si].setColour(juce::Label::textColourId, ui::SaxFXColours::aiBadge);
        mlCcLabels_[si].setJustificationType(juce::Justification::centred);
        midiLearnPanel_.addAndMakeVisible(mlCcLabels_[si]);

        mlLearnBtns_[si].setButtonText("LEARN");
        mlLearnBtns_[si].onClick = [this, i] { startLearning(i); };
        midiLearnPanel_.addAndMakeVisible(mlLearnBtns_[si]);

        mlClearBtns_[si].setButtonText("X");
        mlClearBtns_[si].onClick = [this, i] { clearMapping(i); };
        midiLearnPanel_.addAndMakeVisible(mlClearBtns_[si]);
    }

    addChildComponent(midiLearnPanel_);  // invisible par défaut

    midiLearnBtn_.setButtonText("MIDI LEARN");
    midiLearnBtn_.setClickingTogglesState(true);
    midiLearnBtn_.onClick = [this] {
        midiLearnVisible_ = midiLearnBtn_.getToggleState();
        midiLearnPanel_.setVisible(midiLearnVisible_);
        resized();
        repaint();
    };
    addAndMakeVisible(midiLearnBtn_);

    // ── Menu FILES (barre de titre) ───────────────────────────────────────────
    filesMenuButton_.setButtonText("FILES");
    filesMenuButton_.onClick = [this] { showFilesMenu(); };
    addAndMakeVisible(filesMenuButton_);

    // ── Step Sequencer panel ──────────────────────────────────────────────────

    // File loaded: read PCM, pitch-match if needed, push to Sampler
    stepSeqPanel_->onSlotFileLoaded = [this](int slot, std::string path)
    {
        // Moteur V2 : l'import lit/analyse le fichier (rôles, BPM, tonalité)
        // et charge le PCM dans SlotPlayer. L'UI est notifiée une fois l'analyse prête.
        // sceneIdx capturé maintenant pour écrire dans la bonne scène même si l'utilisateur
        // navigue pendant l'import async.
        const int sceneIdx = facade_.currentSceneIdx();
        facade_.importSampleAsync(slot, path, [this, path, sceneIdx](int s, const engine::AnalysisResult& res) {
            const int loopBts = res.loopBeats;
            const float tRatio = res.timeRatio;
            juce::MessageManager::callAsync([this, s, path, sceneIdx, loopBts, tRatio] {
                // PR3 : matérialise le slot (Inherit → Own avec contenu résolu) dans la bonne scène.
                // sceneIdx peut != currentSceneIdx() si l'utilisateur a navigué pendant l'import.
                sceneStore_.materializeSlot(sceneIdx, s);
                auto& sc2 = sceneStore_.getScene(sceneIdx);
                const auto si = static_cast<std::size_t>(s);
                sc2.slots[si].filePath  = path;
                sc2.slots[si].trimStart = 0;   // trims de l'ancêtre ≠ nouveau fichier : réinitialiser
                sc2.slots[si].trimEnd   = 0;
                sc2.slots[si].delaySend = engine::AutoMixDub::roleStaticDelaySend(activeRoleForSlot(s));
                if (facade_.isSlotLoaded(s))
                    sc2.slots[si].mode = facade_.slotMode(s);
                // Persister loopBeats/timeRatio pour la sauvegarde et la navigation de scène.
                sc2.slots[si].loopBeats = loopBts;
                sc2.slots[si].timeRatio = tRatio;
                // Rôle : rafraîchir depuis le moteur si non-manuel (sinon rôle de l'ancêtre)
                if (!sc2.slots[si].isRoleManual) {
                    const auto info = facade_.getSlotRoleInfo(s);
                    sc2.slots[si].role       = info.role;
                    sc2.slots[si].isRoleManual = info.manual;
                }
                sc2.slots[si].active = engine::SceneStore::computeSlotActive(sc2, si);
                sc2.used = true;
                syncMirrorFrom(sceneIdx);
                stepSeqPanel_->setSlotLoaded(s, true);
                stepSeqPanel_->setSlotWaveform(s, computeEnvelope(facade_.getSlotPcmSnapshot(s)));
                stepSeqPanel_->updateRoleStatus(s);
            });
        });
    };

    // Step toggled: stop sample immediately if the track has no more active steps
    stepSeqPanel_->onStepChanged = [this](int track, int step, bool active)
    {
        facade_.setStep(track, step, active);
        facade_.flipPatternBuffer();
        // SceneDefinition est la source de vérité — mise à jour immédiate au clic.
        if (track >= 0 && track < engine::kMaxSlots && step >= 0 && step < engine::kMaxSteps) {
            auto& sc = editableSceneSlot(track);
            const auto si = static_cast<std::size_t>(track);
            sc.steps[si][static_cast<std::size_t>(step)] = active;
            sc.slots[si].active = engine::SceneStore::computeSlotActive(sc, si);
            syncMirrorFrom(facade_.currentSceneIdx());

            if (!active && !sc.slots[si].active)
                facade_.stopSlot(track);
        }
    };

    // Slot cleared: unload PCM and clear engine state
    stepSeqPanel_->onSlotCleared = [this](int slot)
    {
        facade_.clearSlot(slot);
        stepSeqPanel_->setSlotLoaded(slot, false);
        stepSeqPanel_->updateRoleStatus(slot);
        // PR3 : vider le slot dans le store — geste de slot, matérialise et se propage.
        {
            const int cur = facade_.currentSceneIdx();
            auto& sc = editableSceneSlot(slot);
            const auto si = static_cast<std::size_t>(slot);
            sc.slots[si].filePath.clear();
            sc.slots[si].trimStart = 0;
            sc.slots[si].trimEnd   = 0;
            sc.steps[si].fill(false);
            sc.slots[si].active = false;
            syncMirrorFrom(cur);
        }
    };

    // BPM changed: update sequencer + DSP + sidebar label
    stepSeqPanel_->onBpmChanged = [this](float bpm)
    {
        serumHost_.setBpm(bpm);
        updateSidebarBpm(bpm);
        facade_.setBpm(bpm);
    };

    // Play/stop — StepSequencerPanel already calls seq_.setPlaying(); stop samples immediately
    stepSeqPanel_->onPlayChanged = [this](bool playing)
    {
        if (playing) {
            // PR2 : le miroir doit décrire ce qui est chargé — importSampleAsync n'écrit
            // jamais le miroir, et activateSceneStopped le lit (clearSlot si filePath vide).
            syncV2SceneLive(facade_.currentSceneIdx());
            facade_.activateSceneStopped(facade_.currentSceneIdx());
            {
                const int pi = facade_.currentSceneIdx();
                const auto psc = sceneStore_.resolveScene(pi);
                for (int t = 0; t < 9; ++t)
                    juce::Logger::writeToLog("[LEN] PLAY scene=" + juce::String(pi) + " track=" + juce::String(t)
                        + " store=" + juce::String(psc.trackBarCounts[static_cast<std::size_t>(t)])
                        + " mirror=" + juce::String(facade_.scene(pi).trackBarCounts[static_cast<std::size_t>(t)])
                        + " write=" + juce::String(facade_.getTrackStepCount(t) / 16)
                        + " playing=" + juce::String(facade_.getPlayingStepCount(t) / 16));
            }
            facade_.play();
        } else {
            facade_.stop();
        }
        serumHost_.setIsPlaying(playing);
        if (playing)
            serumHost_.resetPlaybackPosition();
        else
            serumHost_.sendAllNotesOff();
    };

    // Volume per slot — user fader, multiplied on top of AI normalization gain
    stepSeqPanel_->onVolumeChanged = [this](int slot, float userGain)
    {
        auto& sc = editableSceneSlot(slot);
        sc.slots[static_cast<std::size_t>(slot)].userGain = userGain;
        sc.isGainManual[static_cast<std::size_t>(slot)] = true;
        stepSeqPanel_->setSlotGainManual(slot, true);
        facade_.setSlotGain(slot, userGain);
        syncMirrorFrom(facade_.currentSceneIdx());
    };

    // Mute per slot — relancer le magic mix ici causait une perte de gain sur les autres
    // slots (l'IA recalcule l'équilibre avec un slot de plus/moins et peut produire gain≈0
    // sur la basse ou un autre slot). Le mute est appliqué directement ; le prochain
    // triggerAI() (bouton ⚡) reprendra l'état de mute courant pour recalibrer.
    stepSeqPanel_->onMutedChanged = [this](int slot, bool muted)
    {
        const bool quantize = !muted && facade_.isPlaying();
        facade_.setSlotMuted(slot, muted, quantize);
        // PR3 : persister le mute (sans écriture, un slot hérité rejouerait non-muté après nav).
        {
            auto& sc = editableSceneSlot(slot);
            sc.slots[static_cast<std::size_t>(slot)].muted = muted;
            syncMirrorFrom(facade_.currentSceneIdx());
        }
    };

    // Magic Mix ⚡ — le callback du panel (backup, au cas où) n'est plus utilisé pour le toggle
    stepSeqPanel_->onMagicButtonPressed = nullptr;

    // ── Swing ─────────────────────────────────────────────────────────────────
    stepSeqPanel_->onSwingChanged = [this](float v) { facade_.setSwing(v); };

    // ── Magic mix V2 (worker EngineFacade) — callback unique de fin ────────────
    // Le worker V2 détecte les types + applique le mix d'un bloc (aucun rechargement
    // PCM — invariant transparence) puis appelle ce callback sur le message thread.
    // Distinction apply/revert via facade_.isMagicActive().
    facade_.setMagicMixDoneCallback([this]
    {
        // Per-slot content-type accent colours (mirrors StepSequencerPanel::trackColour)
        static const juce::Colour kSlotColours[9] = {
            juce::Colour { 0xFF22D3EE }, juce::Colour { 0xFF2DD4BF },
            juce::Colour { 0xFF22D3EE }, juce::Colour { 0xFF38BDF8 },
            juce::Colour { 0xFF2DD4BF }, juce::Colour { 0xFF38BDF8 },
            juce::Colour { 0xFF22D3EE }, juce::Colour { 0xFF38BDF8 },
            juce::Colour { 0xFF2DD4BF },  // Teal Givré (DRM)
        };

        if (!facade_.isMagicActive())
        {
            // Revert : restaurer le tag de rôle par défaut pour les slots chargés
            // (ne jamais effacer complètement — le type reste visible).
            {
                using MT = engine::mix::MixContentType;
                static constexpr MT kDefaultTypes[9] = {
                    MT::LOOP, MT::BASS, MT::KICK, MT::SNARE, MT::HIHAT,
                    MT::PAD, MT::SYNTH, MT::PERC, MT::LOOP,
                };
                auto& sc = sceneStore_.getScene(facade_.currentSceneIdx());
                // v27 : revert libère les faders manuels (prochain AI pourra écraser)
                sc.isGainManual.fill(false);
                sc.isSerumGainManual = false;
                for (int i = 0; i < 9; ++i) stepSeqPanel_->setSlotGainManual(i, false);
                syncMirrorFrom(facade_.currentSceneIdx());
                for (int i = 0; i < 9; ++i)
                {
                    const auto& sl    = sc.slots[static_cast<std::size_t>(i)];
                    const bool loaded = !sl.filePath.empty();
                    if (!loaded) { stepSeqPanel_->setSlotContentType(i, ""); continue; }
                    const auto mt = (sl.role != engine::SlotRole::Unknown
                                     && sl.role != engine::SlotRole::Fx)
                        ? engine::roleToMixType(sl.role) : kDefaultTypes[i];
                    stepSeqPanel_->setSlotContentType(i, engine::mix::contentTypeName(mt),
                                                     sl.isRoleManual);
                }
            }
            stepSeqPanel_->setMagicActive(false);
        }
        else
        {
            // Apply : tags de type + dub delay ON.
            for (int i = 0; i < 9; ++i)
            {
                const auto type   = facade_.getDetectedType(i);
                const bool loaded = !facade_.slotFilePath(i).empty();
                if (loaded)
                    stepSeqPanel_->setSlotContentType(
                        i, engine::mix::contentTypeName(type),
                        facade_.getSlotRoleInfo(i).manual);
            }
            stepSeqPanel_->setMagicActive(true);

            // Sync visuel du bouton ON
            juce::MessageManager::callAsync([this]
            {
                dubDelayEnableBtn_.setToggleState(true, juce::dontSendNotification);
            });

            // Appliquer les gains IA comme point de départ des faders + scènes
            // (persistance projet). L'application runtime a déjà été faite par le
            // worker (setSlotMixState → SlotPlayer).
            {
                const int curScene = facade_.currentSceneIdx();
                const auto resolved = sceneStore_.resolveScene(curScene);
                bool anyWritten = false;
                for (int i = 0; i < 9; ++i)
                {
                    const auto ms = facade_.getSlotMixState(i);
                    if (!ms.applied || ms.gain <= 0.f) continue;
                    const auto si = static_cast<std::size_t>(i);
                    if (resolved.slots[si].filePath.empty()) continue;  // §11-P2 : pas de barrière sur slot vide
                    auto& sc = editableSceneSlot(i);
                    if (sc.isGainManual[si]) continue; // v27 : fader manuel bloque l'AI
                    sc.slots[si].gain     = ms.gain;
                    sc.slots[si].userGain = ms.gain;
                    stepSeqPanel_->setSlotVolume(i, ms.gain);
                    anyWritten = true;
                }
                if (anyWritten) syncMirrorFrom(curScene);
            }

            // Normalise le gain Serum vers un niveau RMS cible (≈ −14 dBFS).
            // Déclenché une seule fois par run magic mix — n'écrase pas les réglages manuels.
            if (serumHost_.isLoaded() && serumMixFeatures_.rms > 0.01f)
            {
                auto& scSerum = sceneStore_.getScene(facade_.currentSceneIdx());
                if (scSerum.isSerumGainManual) { /* manuel bloque AI */ }
                else {
                    constexpr float kSerumTargetRms = 0.18f;
                    int activeCount = 0;
                    for (const auto& sl : scSerum.slots) if (!sl.filePath.empty()) ++activeCount;
                    const float dScale = (activeCount >= 6) ? 0.95f : (activeCount <= 2) ? 1.15f : (activeCount >= 4) ? 1.05f : 1.10f;
                    const float normGain = juce::jlimit(0.2f, 3.0f,
                        (kSerumTargetRms * dScale) / (serumMixFeatures_.rms + 1e-6f));
                    serumUserGain_.store(normGain, std::memory_order_relaxed);
                    scSerum.serumGain = normGain;
                }
            }
        }

        mixStateDirty_ = true;
    });

    // Choix du menu rôle unique (zone rôle à gauche, item "Rôle…" du menu
    // LOAD, clic droit ●) — méthode moteur unique + refresh immédiat
    // (le timer 30 Hz ne sert qu'à récupérer la fin d'analyse async).
    stepSeqPanel_->onTypeOverrideChanged = [this](int slot, int typeIndex)
    {
        facade_.setSlotRoleChoice(slot, typeIndex);
        stepSeqPanel_->updateRoleStatus(slot);
        // Sync MC-side + mettre à jour le tag amber (orange si forcé, amber si auto).
        {
            const auto info = facade_.getSlotRoleInfo(slot);
            auto& sc = editableSceneSlot(slot);
            sc.slots[static_cast<std::size_t>(slot)].role = info.role;
            sc.slots[static_cast<std::size_t>(slot)].isRoleManual = info.manual;
            if (info.role != engine::SlotRole::Unknown)
            {
                const auto mt = engine::roleToMixType(info.role);
                if (mt != engine::mix::MixContentType::OTHER)
                    stepSeqPanel_->setSlotContentType(slot,
                        engine::mix::contentTypeName(mt), info.manual);
            }
            syncMirrorFrom(facade_.currentSceneIdx());
        }
        stepSeqPanel_->repaint();   // contour manuel peint en paintOverChildren : immédiat
        // Re-lancer l'IA avec le nouveau type
        triggerAI();
    };

    // Éditeur de sample (bouton [ED])
    stepSeqPanel_->onEditPressed = [this](int slot) { openSampleEditor(slot); };

    // ── Clipboard track ───────────────────────────────────────────────────────
    stepSeqPanel_->onTrackCopyRequest = [this](int slot)
    {
        auto& cb = trackClipboard_;
        cb.steps    = {};
        const int numSteps = facade_.getTrackStepCount(slot);
        for (int s = 0; s < numSteps; ++s)
            cb.steps[static_cast<std::size_t>(s)] = facade_.getStep(slot, s);
        cb.barCount = facade_.getTrackBarCount(slot);
        cb.filePath = stepSeqPanel_->getSlotFilePath(slot);
        cb.gain     = facade_.getSlotGain(slot);
        cb.muted    = facade_.isSlotMuted(slot);
        cb.valid    = true;
        stepSeqPanel_->hasPasteData = true;
    };

    stepSeqPanel_->onTrackPasteRequest = [this](int slot)
    {
        if (!trackClipboard_.valid) return;
        captureCurrentScene(CaptureReason::UserAction);
        const auto& cb = trackClipboard_;

        // Pattern
        stepSeqPanel_->setTrackStepCount(slot, cb.barCount * 16);
        const int numSteps = cb.barCount * 16;
        facade_.setTrackBarCount(slot, cb.barCount);
        for (int s = 0; s < numSteps; ++s)
        {
            stepSeqPanel_->setStepState(slot, s, cb.steps[static_cast<std::size_t>(s)]);
            facade_.setStep(slot, s, cb.steps[static_cast<std::size_t>(s)]);
        }
        facade_.flipPatternBuffer();

        // Gain + mute
        facade_.setSlotGain(slot, cb.gain);
        facade_.setSlotMuted(slot, cb.muted);
        stepSeqPanel_->setSlotMuted(slot, cb.muted);

        // Sample (si différent)
        if (!cb.filePath.empty() && cb.filePath != stepSeqPanel_->getSlotFilePath(slot))
        {
            loadSampleIntoSlot(slot, cb.filePath);
            stepSeqPanel_->setSlotFilePath(slot, cb.filePath);
        }

        // Mettre à jour la scène courante en mémoire
        {
            const int cur = facade_.currentSceneIdx();
            auto& sc = editableSceneSlot(slot);
            const auto si = static_cast<std::size_t>(slot);
            for (int s2 = 0; s2 < numSteps; ++s2)
                sc.steps[si][static_cast<std::size_t>(s2)] = cb.steps[static_cast<std::size_t>(s2)];
            sc.slots[si].gain          = cb.gain;
            sc.slots[si].userGain      = cb.gain;
            sc.trackBarCounts[si]      = cb.barCount;
            sc.slots[si].muted         = cb.muted;
            if (!cb.filePath.empty())
                sc.slots[si].filePath  = cb.filePath;
            sc.slots[si].active = engine::SceneStore::computeSlotActive(sc, si);
            syncMirrorFrom(cur);
        }
    };

    stepSeqPanel_->onPitchOffsetChanged = [this](int slot, float semitones)
    {
        onPitchOffsetChanged(slot, semitones);
    };

    // Changement de longueur de pattern via le menu pageLabel_
    stepSeqPanel_->onTrackBarCountChanged = [this](int track, int bars)
    {
        facade_.setTrackBarCount(track, bars);
        facade_.flipPatternBuffer();
        // SceneDefinition authoritative — mise à jour immédiate du barCount.
        if (track >= 0 && track < engine::kMaxSlots)
        {
            auto& sc = editableSceneSlot(track);
            const auto si = static_cast<std::size_t>(track);
            sc.trackBarCounts[si] = bars;
            sc.slots[si].active   = engine::SceneStore::computeSlotActive(sc, si);
            syncMirrorFrom(facade_.currentSceneIdx());
        }
    };

    // Override manuel du mode de lecture (clic droit → "Mode de lecture...")
    stepSeqPanel_->onSlotModeChanged = [this](int slot, int mode)
    {
        const engine::PlayMode pm = (mode == 1) ? engine::PlayMode::Free
                                  : (mode == 2) ? engine::PlayMode::LoopSync
                                  :               engine::PlayMode::OneShot;
        facade_.setSlotMode(slot, pm);
        // Persister l'override dans la scène courante pour la sauvegarde.
        {
            auto& sc = editableSceneSlot(slot);
            sc.playModeOverrides[static_cast<std::size_t>(slot)] = mode;
            syncMirrorFrom(facade_.currentSceneIdx());
        }
    };

    // Playhead ratio for waveform animation (approx — audio thread value, GUI read)
    stepSeqPanel_->getSlotPlayhead = [this](int slot) -> float
    {
        return facade_.getSlotPlayheadRatio(slot);
    };

    // VU meter — real per-slot output peak from audio thread (reflects gain/mute)
    stepSeqPanel_->getSlotLevel = [this](int slot) -> float
    {
        return facade_.getSlotOutputPeak(slot);
    };

    // Solo per slot
    stepSeqPanel_->onSoloChanged = [this](int slot, bool soloed)
    {
        facade_.setSlotSolo(slot, soloed);
    };

    // Ducking display — le ducking V2 est géré en interne par AutoMix (sidechain)
    // et n'est pas exposé à l'UI ; on renvoie 1.0 (pas de duck externe visible).
    stepSeqPanel_->getDuckingGain = [this]() -> float
    {
        return 1.0f;
    };

    // Input RMS — RMS maître du graphe V2.
    stepSeqPanel_->getInputRms = [this]() -> float
    {
        return facade_.getMasterRms();
    };

    // ── Master key selector (sidebar) ─────────────────────────────────────────
    // ── Dub Delay global bus
    dubDelayLabel_.setText("DUB DELAY", juce::dontSendNotification);
    dubDelayLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(9.5f).withStyle("Bold")));
    dubDelayLabel_.setColour(juce::Label::textColourId, ui::SaxFXColours::aiBadge);
    dubDelayLabel_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(dubDelayLabel_);

    dubDelayEnableBtn_.setButtonText("ON");
    dubDelayEnableBtn_.setClickingTogglesState(true);
    dubDelayEnableBtn_.onStateChange = [this] {
        facade_.delay().setEnabled(dubDelayEnableBtn_.getToggleState());
    };
    addAndMakeVisible(dubDelayEnableBtn_);

    dubDelayFreezeBtn_.setButtonText("FREEZE");
    dubDelayFreezeBtn_.setClickingTogglesState(true);
    dubDelayFreezeBtn_.onStateChange = [this] {
        facade_.delay().setFreeze(dubDelayFreezeBtn_.getToggleState());
    };
    addAndMakeVisible(dubDelayFreezeBtn_);

    auto setupDubSlider = [](juce::Slider& s, double lo, double hi, double def) {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setRange(lo, hi, 0.01);
        s.setValue(def, juce::dontSendNotification);
    };
    setupDubSlider(dubDelaySendSlider_,     0.0, 1.0,  0.20);
    setupDubSlider(dubDelayWetSlider_,      0.0, 1.0,  0.28);
    setupDubSlider(dubDelayFeedbackSlider_, 0.0, 0.95, 0.48);
    setupDubSlider(dubDelayToneSlider_,     0.0, 1.0,  0.55);
    setupDubSlider(dubDelayDriveSlider_,    0.0, 1.0,  0.15);

    dubDelaySendSlider_    .onValueChange = [this] {
        facade_.delay().setSend(static_cast<float>(dubDelaySendSlider_.getValue()));
    };
    dubDelayWetSlider_.onValueChange = [this] {
        const float v = static_cast<float>(dubDelayWetSlider_.getValue());
        auto& sc = editableSceneLevel();
        sc.dubDelayWet = v;
        facade_.delay().setWet(v);
        syncMirrorFrom(facade_.currentSceneIdx());
    };
    dubDelayFeedbackSlider_.onValueChange = [this] {
        const float v = static_cast<float>(dubDelayFeedbackSlider_.getValue());
        auto& sc = editableSceneLevel();
        sc.dubDelayFeedback = v;
        facade_.delay().setFeedback(v);
        syncMirrorFrom(facade_.currentSceneIdx());
    };
    dubDelayToneSlider_.onValueChange = [this] {
        const float v = static_cast<float>(dubDelayToneSlider_.getValue());
        auto& sc = editableSceneLevel();
        sc.dubDelayTone = v;
        facade_.delay().setTone(v);
        syncMirrorFrom(facade_.currentSceneIdx());
    };
    dubDelayDriveSlider_.onValueChange = [this] {
        const float v = static_cast<float>(dubDelayDriveSlider_.getValue());
        auto& sc = editableSceneLevel();
        sc.dubDelayDrive = v;
        facade_.delay().setDrive(v);
        syncMirrorFrom(facade_.currentSceneIdx());
    };

    addAndMakeVisible(dubDelaySendSlider_);
    addAndMakeVisible(dubDelayWetSlider_);
    addAndMakeVisible(dubDelayFeedbackSlider_);
    addAndMakeVisible(dubDelayToneSlider_);
    addAndMakeVisible(dubDelayDriveSlider_);

    dubDelayDivCombo_.addItem("1/8",   1);
    dubDelayDivCombo_.addItem("1/4",   2);
    dubDelayDivCombo_.addItem("1/2",   3);
    dubDelayDivCombo_.addItem("1 bar", 4);
    dubDelayDivCombo_.setSelectedId(2, juce::dontSendNotification);
    dubDelayDivCombo_.onChange = [this] {
        facade_.delay().setDiv(dubDelayDivCombo_.getSelectedId() - 1);
    };
    addAndMakeVisible(dubDelayDivCombo_);


    static const char* kNoteNames[12] = {
        "C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"
    };
    // ID 100 = sentinelle "Aucune" (pas de tonalité définie) ; IDs 1-12 = notes C-B.
    masterKeyCombo_.addItem("Aucune", 100);
    for (int i = 0; i < 12; ++i)
        masterKeyCombo_.addItem(kNoteNames[i], i + 1);
    masterKeyCombo_.setSelectedId(100, juce::dontSendNotification);
    masterKeyCombo_.onChange = [this] {
        const int sid = masterKeyCombo_.getSelectedId();
        if (sid == 100) {
            masterKeyRoot_      = -1;
            masterKeySetByUser_ = false;  // retour à "Aucune" → désarme key-match
        } else {
            const int newRoot = sid - 1;
            // Arme uniquement sur un vrai changement vers une tonalité réelle.
            // Protège contre onChange fantôme (JUCE peut le déclencher sans vrai changement).
            if (newRoot != masterKeyRoot_)
                masterKeySetByUser_ = true;
            masterKeyRoot_ = newRoot;
        }
        // Mode combo n'a de sens que si une tonique réelle est définie.
        masterKeyModeCombo_.setEnabled(masterKeyRoot_ >= 0);
        applyMasterKey();
    };
    addAndMakeVisible(masterKeyCombo_);

    masterKeyModeCombo_.addItem("Major", 1);
    masterKeyModeCombo_.addItem("Minor", 2);
    masterKeyModeCombo_.setSelectedId(1, juce::dontSendNotification);
    masterKeyModeCombo_.setEnabled(false);  // désactivé tant que la tonique est "Aucune"
    masterKeyModeCombo_.onChange = [this] {
        masterKeyMajor_ = (masterKeyModeCombo_.getSelectedId() == 1);
        applyMasterKey();
    };
    addAndMakeVisible(masterKeyModeCombo_);

    // ── Portée musicale + gamme ───────────────────────────────────────────────
    scaleTypeCombo_.addItem("Major",          1);
    scaleTypeCombo_.addItem("Minor",          2);
    scaleTypeCombo_.addItem("Pentatonic Maj", 3);
    scaleTypeCombo_.addItem("Pentatonic Min", 4);
    scaleTypeCombo_.addItem("Blues",          5);
    scaleTypeCombo_.addItem("Dorian",         6);
    scaleTypeCombo_.setSelectedId(1, juce::dontSendNotification);
    scaleTypeCombo_.onChange = [this] {
        const auto t = static_cast<ui::ScaleType>(scaleTypeCombo_.getSelectedId() - 1);
        scaleStaff_.setKey(masterKeyRoot_, t);
        updateMelodyAssistant();
    };
    addAndMakeVisible(scaleTypeCombo_);

    assistCombo_.addItem("Assistant : off",    1);
    assistCombo_.addItem("Assistant : accord", 2);
    assistCombo_.addItem(juce::String::fromUTF8("Assistant : motif rythm\xc3\xa9"), 3);
    assistCombo_.addItem(juce::String::fromUTF8("Assistant : motif a\xc3\xa9r\xc3\xa9"), 4);
    assistCombo_.addItem("Assistant : continuer", 5);
    assistCombo_.setSelectedId(1, juce::dontSendNotification);
    assistCombo_.onChange = [this] { updateMelodyAssistant(); };
    addAndMakeVisible(assistCombo_);
    updateMelodyAssistant();

    midiMonitorLabel_.setFont(juce::Font(juce::FontOptions{}.withHeight(11.f)));
    midiMonitorLabel_.setColour(juce::Label::textColourId, ui::SaxFXColours::aiBadge);
    midiMonitorLabel_.setJustificationType(juce::Justification::centredRight);
    midiMonitorLabel_.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(midiMonitorLabel_);

    keyboard_.setAvailableRange(36, 84);
    keyboard_.setScrollButtonsVisible(false);
    keyboard_.setVelocity(0.8f, false);
    keyboard_.setKeyPressBaseOctave(5);                       // première touche = C3
    keyboard_.clearKeyMappings();
    const juce::String azertyKeys("qzsedftgyhujkolpm");       // disposition piano sur AZERTY
    for (int i = 0; i < azertyKeys.length(); ++i)
        keyboard_.setKeyPressForNote(juce::KeyPress(azertyKeys[i]), i);
    keyboard_.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, ui::SaxFXColours::textSecondary);
    keyboard_.setColour(juce::MidiKeyboardComponent::blackNoteColourId, ui::SaxFXColours::background);
    keyboard_.setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, ui::SaxFXColours::cardBorder);
    keyboard_.setColour(juce::MidiKeyboardComponent::textLabelColourId, ui::SaxFXColours::background);
    keyboard_.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, ui::SaxFXColours::neonCyan);
    keyboard_.setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId,
                        ui::SaxFXColours::neonCyan.withAlpha(0.35f));
    keyboardState_.addListener(this);
    addAndMakeVisible(keyboard_);
    addAndMakeVisible(scaleStaff_);
    scaleStaff_.setKey(masterKeyRoot_, ui::ScaleType::Major);

    // Initial BPM
    facade_.setBpm(120.f);
    serumHost_.setBpm(120.f);

    // Auto-lancement IA au démarrage (après init audio)
    juce::MessageManager::callAsync([this] { triggerAI(); });

    setSize(1280, 900);
    setAudioChannels(1, 2);
    deviceManager.addChangeListener(this);   // audit ouvertures device
    midiManager_.start(deviceManager);
    startTimerHz(30);
}

MainComponent::~MainComponent()
{
    keyboardState_.removeListener(this);
    recorder_.stopRecording();
    doAutosave();
    // Restore default look and feel and release SAX-OS look
    setLookAndFeel(nullptr);
    saxOsLookAndFeel_.reset();
    stopTimer();
    midiManager_.stop();
    deviceManager.removeChangeListener(this);
    shutdownAudio();
}

//==============================================================================

void MainComponent::loadSampleIntoSlot(int slot, const std::string& path)
{
    stepSeqPanel_->setSlotLoaded(slot, true);
    if (slot >= 0 && slot < 9)
    {
        using MT = engine::mix::MixContentType;
        static constexpr MT kDefaultTypes[9] = {
            MT::LOOP, MT::BASS, MT::KICK, MT::SNARE, MT::HIHAT,
            MT::PAD, MT::SYNTH, MT::PERC, MT::LOOP,
        };
        // PR2 §7.1 : résolu — un slot hérité a le rôle de l'ancêtre, pas {} brut
        const auto scResolved = sceneStore_.resolveScene(facade_.currentSceneIdx());
        const auto& slRef = scResolved.slots[static_cast<std::size_t>(slot)];
        const auto mt = (slRef.role != engine::SlotRole::Unknown
                         && slRef.role != engine::SlotRole::Fx)
            ? engine::roleToMixType(slRef.role) : kDefaultTypes[slot];
        stepSeqPanel_->setSlotContentType(slot, engine::mix::contentTypeName(mt), slRef.isRoleManual);
    }
    stepSeqPanel_->setSlotWaveform(slot, {});   // placeholder immédiat

    // PR2 §7.1 : trims résolus — sinon AssetId = assetIdFor(path, 0, 0) ≠ celui de l'ancêtre
    const auto sc = sceneStore_.resolveScene(facade_.currentSceneIdx());
    const int ts = sc.slots[static_cast<std::size_t>(slot)].trimStart;
    const int te = sc.slots[static_cast<std::size_t>(slot)].trimEnd;
    const engine::AssetId id = engine::assetIdFor(path, ts, te);

    juce::Component::SafePointer<MainComponent> safeThis(this);
    waveformCache_.request(slot, path, ts, te, id,
        [safeThis](int s, std::vector<float> env)
        {
            if (auto* mc = safeThis.getComponent())
                mc->stepSeqPanel_->setSlotWaveform(s, std::move(env));
        });
}

// ─────────────────────────────────────────────────────────────────────────────
// applyMasterKey — propagate master key to MusicContext
// ─────────────────────────────────────────────────────────────────────────────
void MainComponent::applyMasterKey()
{
    {
        const auto t = static_cast<ui::ScaleType>(scaleTypeCombo_.getSelectedId() - 1);
        scaleStaff_.setKey(masterKeyRoot_, t);  // -1 = Aucune → rebuildNoteInfos() efface la portée
    }
    updateMelodyAssistant();
}

// Rend visible ce qui arrive du clavier et ce qui part vers Serum.
void MainComponent::updateMidiMonitor()
{
    const auto names = [](const NoteMask& mask)
    {
        juce::StringArray out;
        for (int n = 0; n < 128; ++n)
            if ((mask[static_cast<std::size_t>(n >> 6)].load(std::memory_order_relaxed) >> (n & 63)) & 1)
                out.add(juce::MidiMessage::getMidiNoteName(n, true, true, 3));
        return out.joinIntoString(" ");
    };
    if (const auto in = names(notesIn_); in.isNotEmpty())     lastNotesIn_  = in;
    if (const auto out = names(notesOut_); out.isNotEmpty())  lastNotesOut_ = out;

    midiMonitorLabel_.setText(lastNotesIn_.isEmpty()
                                  ? midiManager_.deviceStatus()
                                  : (melodyAssistant_.isContinuing()
                                         ? juce::String("L'assistant continue")
                                         : juce::String::fromUTF8("Jou\xc3\xa9 : ") + lastNotesIn_)
                                        + juce::String::fromUTF8("   \xe2\x86\x92   Serum : ") + lastNotesOut_,
                              juce::dontSendNotification);
}

void MainComponent::handleNoteOn(juce::MidiKeyboardState*, int channel, int note, float velocity)
{
    midiManager_.playSynth(juce::MidiMessage::noteOn(channel, note, velocity));
}

void MainComponent::handleNoteOff(juce::MidiKeyboardState*, int channel, int note, float)
{
    midiManager_.playSynth(juce::MidiMessage::noteOff(channel, note));
}

void MainComponent::updateMelodyAssistant()
{
    using Assist = midi::MelodyAssistant;

    // Sans tonalité, l'assistant n'a pas de gamme où prendre ses notes.
    const bool hasKey = masterKeyRoot_ >= 0;
    if (hasKey != assistCombo_.isEnabled())
    {
        assistCombo_.setEnabled(hasKey);
        assistCombo_.setSelectedId(0, juce::dontSendNotification);   // force le rafraîchissement du texte
        assistCombo_.changeItemText(1, hasKey ? juce::String("Assistant : off")
                                              : juce::String::fromUTF8("Assistant : choisir une tonalit\xc3\xa9"));
        assistCombo_.setSelectedId(1, juce::dontSendNotification);
    }

    // Majeur/mineur vient de la tonalité du projet. La gamme affichée ne compte
    // que pour Dorian, qui remplace le mineur naturel.
    const bool dorian = scaleTypeCombo_.getSelectedId() - 1 == static_cast<int>(ui::ScaleType::Dorian);
    const auto scale  = masterKeyMajor_ ? Assist::Scale::Major
                      : dorian          ? Assist::Scale::Dorian
                                        : Assist::Scale::Minor;
    melodyAssistant_.setConfig(static_cast<Assist::Mode>(assistCombo_.getSelectedId() - 1),
                               masterKeyRoot_, scale);
}

// ─────────────────────────────────────────────────────────────────────────────
// computeEnvelope — builds a peak-amplitude envelope (bins values, 0..1)
// Called on the GUI thread after sample load; safe and fast (<1ms for 200 bins).
// ─────────────────────────────────────────────────────────────────────────────
std::vector<float> MainComponent::computeEnvelope(const std::vector<float>& pcm, int bins)
{
    if (pcm.empty()) return {};
    std::vector<float> env(static_cast<std::size_t>(bins), 0.f);
    const int total = static_cast<int>(pcm.size());
    for (int b = 0; b < bins; ++b)
    {
        const int first = b * total / bins;
        const int last  = std::min(total, (b + 1) * total / bins);
        float peak = 0.f;
        for (int i = first; i < last; ++i)
            peak = std::max(peak, std::abs(pcm[static_cast<std::size_t>(i)]));
        env[static_cast<std::size_t>(b)] = peak;
    }
    return env;
}

// ─────────────────────────────────────────────────────────────────────────────
// openSampleEditor — ouvre la fenêtre waveform + trim pour un slot
// ─────────────────────────────────────────────────────────────────────────────
void MainComponent::openSampleEditor(int slot)
{
    auto pcm = facade_.getSlotPcmSnapshot(slot);
    if (pcm.empty()) return;
    const float slotSr = facade_.getSlotPcmSampleRate(slot);
    const float sr     = (slotSr > 0.f) ? slotSr : static_cast<float>(currentSampleRate_);

    // Arrêter le morceau pour permettre d'écouter le sample en isolation
    if (facade_.isPlaying())
        stepSeqPanel_->triggerPlay();

    const juce::String fileName =
        juce::File(stepSeqPanel_->getSlotFilePath(slot))
            .getFileNameWithoutExtension();
    const juce::String title =
        "Edit Sample  —  " + (fileName.isEmpty() ? "S" + juce::String(slot + 1) : fileName)
        + "  [S" + juce::String(slot + 1) + "]";

    // Offset du snapshot dans le fichier d'origine (coordonnées fichier).
    // Le snapshot du sampler est déjà tronqué par applyScene — les indices retournés
    // par l'éditeur sont relatifs à ce snapshot, pas au fichier complet.
    // On additionne cet offset pour que trimStart/trimEnd restent toujours en
    // coordonnées fichier, quel que soit le nombre d'éditions successives.
    const int fileTrimOffset =
        sceneStore_.resolveScene(facade_.currentSceneIdx())
                     .slots[static_cast<std::size_t>(slot)].trimStart;

    auto* editor = new ui::SampleEditorComponent(std::move(pcm), sr);

    editor->onApply = [this, slot, fileTrimOffset](int startSample, int endSample)
    {
        auto snapshot = facade_.getSlotPcmSnapshot(slot);
        const int total = static_cast<int>(snapshot.size());
        const int s = juce::jlimit(0, total - 1, startSample);
        const int e = juce::jlimit(s + 1, total,  endSample);
        std::vector<float> trimmed(snapshot.begin() + s, snapshot.begin() + e);
        const float sr = facade_.getSlotPcmSampleRate(slot);

        // Appliquer au slot courant (moteur V2 : reload PCM trimé)
        facade_.reloadSlotPcm(slot, trimmed, sr);

        // Convertir en coordonnées fichier : ajouter l'offset du snapshot courant.
        // Sans cette correction, chaque réouverture de projet décale le trim du
        // nombre de samples correspondant au trimStart de la scène précédente.
        const int fileS = fileTrimOffset + s;
        const int fileE = fileTrimOffset + e;

        const std::string filePath = stepSeqPanel_->getSlotFilePath(slot);
        // Matérialise le slot courant avant d'écrire les trims
        editableSceneSlot(slot);
        // Écrire les trims seulement dans les slots Own qui partagent ce fichier
        for (int si2 = 0; si2 < kMaxScenes; ++si2)
            for (int t = 0; t < 9; ++t)
            {
                auto& scT = sceneStore_.getScene(si2);
                const auto su = static_cast<std::size_t>(t);
                if (!scT.slotOwnership[su]) continue;   // Inherit suit l'ancêtre sans écriture
                if (scT.slots[su].filePath != filePath) continue;
                scT.slots[su].trimStart = fileS;
                scT.slots[su].trimEnd   = fileE;
            }
        syncMirrorFrom(0);  // tous les miroirs (trim change l'AssetId global)

        // Appliquer aux autres slots actuellement chargés avec le même fichier
        for (int t = 0; t < 9; ++t)
            if (t != slot && stepSeqPanel_->getSlotFilePath(t) == filePath)
                facade_.reloadSlotPcm(t, trimmed, sr);
    };

    editor->onPlayRequested = [this, slot]()
    {
        facade_.triggerSlot(slot);
    };

    editor->onStopRequested = [this, slot]()
    {
        facade_.stopSlot(slot, true);
    };

    editor->getPlayheadRatio = [this, slot]() -> float
    {
        return facade_.getSlotPlayheadRatio(slot);
    };

    editor->isSlotPlaying = [this, slot]() -> bool
    {
        return facade_.isSlotPlaying(slot);
    };

    editor->onClose = [this]() { sampleEditorWindow_.reset(); };

    // Fix 1 — fenêtre non-modale : le morceau continue de jouer
    sampleEditorWindow_.reset();
    sampleEditorWindow_ = std::make_unique<SampleEditorWindow>(title, juce::Colour(0xFF0A0A0A));
    sampleEditorWindow_->onClose = [this]() { sampleEditorWindow_.reset(); };
    sampleEditorWindow_->setUsingNativeTitleBar(false);
    sampleEditorWindow_->setContentOwned(editor, true);
    sampleEditorWindow_->setResizable(false, false);
    sampleEditorWindow_->centreWithSize(720, 300);
    sampleEditorWindow_->setVisible(true);
}

void MainComponent::saveProjectToFile(const juce::File& f)
{
    auto path = f.getFullPathName();
    if (!path.endsWithIgnoreCase(".saxfx"))
        path += ".saxfx";

    project::ProjectData data;
    data.projectName = "SaxFX Project";
    data.bpm         = facade_.getBpm();

    // ── Music context ─────────────────────────────────────────────────────
    data.musicContext.keyRoot = masterKeyRoot_;
    data.musicContext.isMajor = masterKeyMajor_;

    // ── Sampler slots + step patterns ─────────────────────────────────────
    for (int i = 0; i < 9; ++i)
    {
        auto& sc    = data.samples[static_cast<std::size_t>(i)];
        sc.filePath = stepSeqPanel_->getSlotFilePath(i);
        sc.gain     = facade_.getSlotGain(i);
        sc.loop     = false;
        sc.oneShot  = true;
        sc.muted    = facade_.isSlotMuted(i);
        sc.gridDiv  = 0;
        for (int s = 0; s < 16; ++s)
            sc.stepPattern[s] = facade_.getStep(i, s);
    }

    // ── AI mix states ─────────────────────────────────────────────────────
    for (int i = 0; i < 9; ++i)
    {
        const auto ms = facade_.getSlotMixState(i);
        auto& sm      = data.slotMix[static_cast<std::size_t>(i)];
        sm.gain    = ms.gain;
        sm.pan     = ms.pan;
        sm.width   = ms.width;
        sm.depth   = ms.depth;
        sm.applied = ms.applied;
    }

    // ── Master key ────────────────────────────────────────────────────────
    data.masterKeyRoot      = masterKeyRoot_;
    data.masterKeyMajor     = masterKeyMajor_;
    data.masterKeySetByUser = masterKeySetByUser_;

    // ── Scenes ────────────────────────────────────────────────────────────
    captureCurrentScene(CaptureReason::Save);
    data.currentScene = facade_.currentSceneIdx();
    for (int si = 0; si < kMaxScenes; ++si)
        data.scenes[static_cast<std::size_t>(si)] = project::toSaveData(sceneStore_.getScene(si));

    // ── v11 — dub delay global bus ────────────────────────────────────────────
    data.dubDelayEnabled  = dubDelayEnableBtn_.getToggleState();
    data.dubDelaySend     = static_cast<float>(dubDelaySendSlider_    .getValue());
    data.dubDelayWet      = static_cast<float>(dubDelayWetSlider_     .getValue());
    data.dubDelayFeedback = static_cast<float>(dubDelayFeedbackSlider_.getValue());
    data.dubDelayTone     = static_cast<float>(dubDelayToneSlider_    .getValue());
    data.dubDelayDrive    = static_cast<float>(dubDelayDriveSlider_   .getValue());
    data.dubDelayDiv      = dubDelayDivCombo_.getSelectedId() - 1;
    data.dubMode          = 0; // toujours Auto

    // ── v12 — MIDI learn bindings ─────────────────────────────────────────────
    data.midiLearnEntries.clear();
    for (const auto& b : midiLearnBindings_)
    {
        if (b.cc < 0) continue;
        project::MidiLearnEntry e;
        e.target = static_cast<int>(b.target);
        e.cc     = b.cc;
        e.min    = b.min;
        e.max    = b.max;
        data.midiLearnEntries.push_back(e);
    }

    // ── Swing global ──────────────────────────────────────────────────────────
    data.swing = facade_.getSwing();

    // Serum preset state + name are captured per-scene in captureCurrentScene().

    if (project::ProjectLoader::save(data, path.toStdString()))
        juce::Logger::writeToLog("Project saved: " + path);
    else
        juce::AlertWindow::showMessageBoxAsync(
            juce::MessageBoxIconType::WarningIcon, "Save failed",
            "Could not write to " + path + ".");
}

void MainComponent::saveProject()
{
    auto chooser = std::make_shared<juce::FileChooser>(
        "Save SaxFX Project", juce::File{}, "*.saxfx");

    chooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this, chooser](const juce::FileChooser& fc)
        {
            const auto results = fc.getResults();
            if (results.isEmpty()) return;
            saveProjectToFile(results[0]);
        });
}

void MainComponent::showFilesMenu()
{
    juce::PopupMenu menu;
    menu.addItem(1, "New Project");
    menu.addItem(2, "Load Project");
    menu.addItem(3, "Save Project");
    menu.addSeparator();
    menu.addItem(4, "Audio Settings");

    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetComponent(filesMenuButton_)
            .withMinimumWidth(180),
        [this](int result)
        {
            switch (result)
            {
                case 1: newProject();        break;
                case 2: doLoadProject();     break;
                case 3: saveProject();       break;
                case 4: openAudioSettings(); break;
                default: break;
            }
        });
}

void MainComponent::newProject()
{
    juce::AlertWindow::showOkCancelBox(
        juce::AlertWindow::WarningIcon,
        "New Project",
        "Creer un nouveau projet ?\nToutes les scenes seront effacees.",
        "Nouveau projet", "Annuler", nullptr,
        juce::ModalCallbackFunction::create([this](int result)
        {
            if (result == 1)
            {
                project::ProjectData empty{};
                applyProjectData(empty);
            }
        }));
}

void MainComponent::doLoadProject()
{
    auto chooser =
        std::make_shared<juce::FileChooser>("Open SaxFX Project", juce::File{}, "*.saxfx");

    chooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, chooser](const juce::FileChooser& fc)
        {
            const auto results = fc.getResults();
            if (results.isEmpty()) return;

            auto data = project::ProjectLoader::load(results[0].getFullPathName().toStdString());
            if (data.has_value())
                applyProjectData(*data);
            else
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::WarningIcon,
                    "Load failed", "Could not parse the .saxfx file.");
        });
}

void MainComponent::openAudioSettings()
{
    auto* selector = new juce::AudioDeviceSelectorComponent(
        deviceManager, 0, 1, 0, 2, true, false, false, false);
    selector->setSize(500, 400);

    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned(selector);
    options.dialogTitle            = "Audio Device Settings";
    options.dialogBackgroundColour = juce::Colours::darkgrey;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

void MainComponent::toggleRecording()
{
    if (recorder_.isRecording())
    {
        recorder_.stopRecording();
        recBtn_.setButtonText(juce::CharPointer_UTF8("\xe2\x97\x8f REC")); // ● REC
        recBtn_.setToggleState(false, juce::dontSendNotification);
        juce::Logger::writeToLog("[REC] stopped");
        return;
    }
    const auto now = juce::Time::getCurrentTime();
    const juce::String suggested = "DubEngine_"
        + now.formatted("%Y%m%d_%H%M%S") + ".wav";
    auto initial = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                       .getChildFile(suggested);
    auto chooser = std::make_shared<juce::FileChooser>(
        "Enregistrer la sortie (WAV 24-bit)", initial, "*.wav");
    juce::Logger::writeToLog("[REC] chooser opened suggested=" + suggested);
    chooser->launchAsync(
        juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
        [this, chooser](const juce::FileChooser& fc)
        {
            auto results = fc.getResults();
            if (results.isEmpty()) return;
            juce::File f = results[0];
            if (f.getFileExtension().isEmpty()) f = f.withFileExtension(".wav");
            if (!recorder_.startRecording(f))
            {
                juce::AlertWindow::showMessageBoxAsync(
                    juce::MessageBoxIconType::WarningIcon,
                    "REC echoue", "Impossible d'ouvrir le fichier WAV.");
                return;
            }
            recBtn_.setButtonText(juce::CharPointer_UTF8("\xe2\x96\xa0 STOP")); // ■ STOP
            recBtn_.setToggleState(true, juce::dontSendNotification);
            juce::Logger::writeToLog("[REC] started -> " + f.getFullPathName());
        });
}

void MainComponent::startTestTone() noexcept
{
    const int sr = static_cast<int>(currentSampleRate_ > 0 ? currentSampleRate_ : 44100.0);
    testToneSamplesLeft_.store(sr, std::memory_order_relaxed);
    testToneLogged_.store(false, std::memory_order_relaxed);
    testToneActive_.store(true,  std::memory_order_relaxed);
    juce::Logger::writeToLog("[DIAG] startTestTone 440Hz (1s, sr=" + juce::String(sr) + ")");
}

void MainComponent::triggerPanic() noexcept
{
    facade_.stopAllSlots(engine::StopMode::Instant);
    facade_.stop();
    melodyAssistant_.requestReset();   // sinon un motif tenu continuerait
    serumHost_.sendAllNotesOff();
}

void MainComponent::doAutosave()
{
    const auto dir = juce::File::getSpecialLocation(
        juce::File::userApplicationDataDirectory).getChildFile("DubEngine");
    dir.createDirectory();
    saveProjectToFile(dir.getChildFile(
        "autosave." + juce::String(autosaveSlot_) + ".saxfx"));
    autosaveSlot_     = (autosaveSlot_ + 1) % 3;
    autosaveFadeTimer_ = 120;
}

void MainComponent::applyProjectData(const project::ProjectData& data)
{
    // Restore BPM
    const float bpm = (data.bpm > 0.f) ? data.bpm : 120.f;
    serumHost_.setBpm(bpm);
    stepSeqPanel_->setBpm(bpm);
    updateSidebarBpm(bpm);
    facade_.setBpm(bpm);

    // Load samples and restore step patterns
    for (int i = 0; i < 9; ++i)
    {
        const auto& sc = data.samples[static_cast<std::size_t>(i)];

        if (!sc.filePath.empty())
        {
            // Moteur V2 : l'import lit/analyse le fichier et charge le PCM
            // dans SlotPlayer (rôles, BPM, tonalité, mode de lecture).
            facade_.importSampleAsync(i, sc.filePath, [this](int s, const engine::AnalysisResult&) {
                juce::MessageManager::callAsync([this, s] {
                    stepSeqPanel_->setSlotLoaded(s, true);
                    stepSeqPanel_->setSlotWaveform(s, computeEnvelope(facade_.getSlotPcmSnapshot(s)));
                    stepSeqPanel_->updateRoleStatus(s);
                });
            });

            stepSeqPanel_->setSlotFilePath(i, sc.filePath);   // updates LCD name

            // Restore saved gain (fallback to unity if not yet set)
            const float savedGain = sc.gain > 0.f ? sc.gain : 1.0f;
            facade_.setSlotGain(i, savedGain);
        }
        else
        {
            // Vide explicitement le slot s'il n'y a pas de sample configuré
            facade_.clearSlot(i);
            stepSeqPanel_->setSlotFilePath(i, "");
            stepSeqPanel_->setSlotLoaded(i, false);
            stepSeqPanel_->setSlotWaveform(i, {});
            stepSeqPanel_->updateRoleStatus(i);
        }

        for (int s = 0; s < 16; ++s)
        {
            const bool active = sc.stepPattern[s];
            stepSeqPanel_->setStepState(i, s, active);
            facade_.setStep(i, s, active);
        }
        facade_.setTrackBarCount(i, facade_.getTrackBarCount(i));

        stepSeqPanel_->setSlotMuted(i, sc.muted);
        facade_.setSlotMuted(i, sc.muted);
    }
    facade_.flipPatternBuffer();

    if (data.musicContext.keyRoot >= 0)
    {
        masterKeyRoot_  = data.musicContext.keyRoot;
        masterKeyMajor_ = data.musicContext.isMajor;
    }

    // Restore MIDI mappings
    midiManager_.clearMappings();
    for (const auto& m : data.midiMappings)
        midiManager_.setNoteMapping(m.midiNote, m.slotIndex);

    // ── v5 — master key ───────────────────────────────────────────────────────
    if (data.version >= 5)
    {
        masterKeyRoot_      = data.masterKeyRoot;
        masterKeyMajor_     = data.masterKeyMajor;
        masterKeySetByUser_ = data.masterKeySetByUser;  // lu directement, pas déduit
        masterKeyCombo_    .setSelectedId(masterKeyRoot_ >= 0 ? masterKeyRoot_ + 1 : 100,
                                          juce::dontSendNotification);
        masterKeyModeCombo_.setSelectedId(masterKeyMajor_ ? 1 : 2, juce::dontSendNotification);
        masterKeyModeCombo_.setEnabled(masterKeyRoot_ >= 0);
        applyMasterKey();
    }

    // ── v5 — AI mix states ────────────────────────────────────────────────────
    if (data.version >= 5)
    {
        for (int i = 0; i < 9; ++i)
        {
            const auto& sm = data.slotMix[static_cast<std::size_t>(i)];
            if (!sm.applied) continue;
            facade_.setSlotMixState(i, sm.gain, sm.pan, sm.width, sm.depth);
        }
    }

    // ── v5 — scenes ───────────────────────────────────────────────────────────
    if (data.version >= 5)
    {
        facade_.setCurrentScene(std::clamp(data.currentScene, 0, kMaxScenes - 1));
        for (int si = 0; si < kMaxScenes; ++si)
            sceneStore_.getScene(si) = project::fromSaveData(data.scenes[static_cast<std::size_t>(si)]);
        // Restore bar counts, step patterns and sample paths for the current scene
        applyScene(facade_.currentSceneIdx());
        updateSceneLabel();

        // Seed toutes les scènes → EngineFacade SceneStore (pour transitions/scènes).
        // L'énergie est calculée dans syncV2SceneImpl (source = miroir résolu).
        syncV2Scenes();
    }

    // ── v11 — dub delay global bus ────────────────────────────────────────────
    if (data.version >= 11)
    {
        dubDelayEnableBtn_  .setToggleState(data.dubDelayEnabled,                        juce::dontSendNotification);
        dubDelaySendSlider_ .setValue      (static_cast<double>(data.dubDelaySend),      juce::dontSendNotification);
        dubDelayWetSlider_  .setValue      (static_cast<double>(data.dubDelayWet),       juce::dontSendNotification);
        dubDelayFeedbackSlider_.setValue   (static_cast<double>(data.dubDelayFeedback),  juce::dontSendNotification);
        dubDelayToneSlider_ .setValue      (static_cast<double>(data.dubDelayTone),      juce::dontSendNotification);
        dubDelayDriveSlider_.setValue      (static_cast<double>(data.dubDelayDrive),     juce::dontSendNotification);
        dubDelayDivCombo_   .setSelectedId (data.dubDelayDiv + 1,                        juce::dontSendNotification);

        facade_.delay().setEnabled (data.dubDelayEnabled);
        facade_.delay().setSend    (data.dubDelaySend);
        facade_.delay().setWet     (data.dubDelayWet);
        facade_.delay().setFeedback(data.dubDelayFeedback);
        facade_.delay().setTone    (data.dubDelayTone);
        facade_.delay().setDrive   (data.dubDelayDrive);
        facade_.delay().setDiv     (data.dubDelayDiv);
    }

// ── v12 — MIDI learn bindings ─────────────────────────────────────────────
    if (data.version >= 12)
    {
        for (auto& b : midiLearnBindings_)
            b.cc = -1;

        for (const auto& e : data.midiLearnEntries)
        {
            if (e.target < 0 || e.target >= midi::kNumTargets) continue;
            if (e.cc < 0 || e.cc >= 128) continue;
            auto& b = midiLearnBindings_[static_cast<std::size_t>(e.target)];
            b.cc  = e.cc;
            b.min = e.min;
            b.max = e.max;
            // Initialiser le smoothing à la valeur CC courante
            targetSmoothed_[static_cast<std::size_t>(e.target)] =
                e.min + midiManager_.getCcValue(e.cc) * (e.max - e.min);
        }
        updateMidiLearnUI();
    }

    // Serum preset state + name are now per-scene — restored by applyScene().

    // ── Swing (absent dans anciens projets → 0 = straight) ───────────────────
    facade_.setSwing(data.swing);
    stepSeqPanel_->setSwing(data.swing);

    juce::Logger::writeToLog("Project loaded: " + juce::String(data.projectName));
}

//==============================================================================
void MainComponent::triggerAI()
{
    if (facade_.isMagicBusy()) return;

    // Le moteur V2 résout les types depuis les rôles du graphe (AudioGraph::slotRole)
    // + overrides manuels (setManualTypeOverride). Le contexte Serum (EWI/VST) est
    // poussé avant le lancement pour la compensation de masquage.
    facade_.setSerumContext(serumMixFeatures_.rms, serumMixFeatures_.spectralCentroid,
                            serumMixFeatures_.midFrac, serumMixFeatures_.highFrac,
                            serumContentTypeForMix(), serumHost_.isLoaded());
    facade_.triggerMagicMix();
}

//==============================================================================
// Audio callbacks
//==============================================================================

void MainComponent::prepareToPlay(int samplesPerBlockExpected, double sampleRate)
{
    ++audioOpenCount_;
    currentSampleRate_ = sampleRate;
    currentBufferSize_ = samplesPerBlockExpected;

    facade_.prepare(sampleRate, samplesPerBlockExpected);
    facade_.setBpm(stepSeqPanel_->getBpm());
    facade_.setSerumHost(&serumHost_);
    facade_.setInputGain(v2InputGain_.load(std::memory_order_relaxed));
    facade_.startMixThread();
    startupFadeLeft_.store(static_cast<int>(sampleRate * 0.08), std::memory_order_relaxed); // 80ms fade-in anti-burst
    v2InputScratchL_.assign(static_cast<size_t>(samplesPerBlockExpected), 0.f);
    v2InputScratchR_.assign(static_cast<size_t>(samplesPerBlockExpected), 0.f);
    recorder_.prepare(sampleRate, samplesPerBlockExpected);

    serumSnapBuf_.assign(samplesPerBlockExpected, 0.f);

    synthMidiIn_.ensureSize(4096);       // pas d'allocation dans le callback audio
    serumMidiBuffer_.ensureSize(4096);

    {
        juce::AudioDeviceManager::AudioDeviceSetup setup;
        deviceManager.getAudioDeviceSetup(setup);
        auto* dev = deviceManager.getCurrentAudioDevice();
        const juce::String uid = dev
            ? (setup.outputDeviceName + "@" + dev->getTypeName())
            : setup.outputDeviceName;
        const auto outCh = setup.outputChannels;
        juce::String chList;
        const int highBit = outCh.getHighestBit();
        for (int b = 0; b <= highBit; ++b)
            if (outCh[b]) chList += juce::String(b) + " ";
        juce::Logger::writeToLog("[AUDIO_DEVICE] prepareToPlay #" + juce::String(audioOpenCount_)
            + "  uid=\"" + uid + "\""
            + "  sr=" + juce::String(sampleRate, 0)
            + "  buf=" + juce::String(samplesPerBlockExpected)
            + " (" + juce::String(1000.0 * samplesPerBlockExpected / sampleRate, 1) + " ms)"
            + "  activeOutMask=0x" + juce::String::toHexString(static_cast<int>(outCh.toInteger()))
            + "  nCh=" + juce::String(outCh.countNumberOfSetBits())
            + "  chIdx=[" + chList.trimEnd() + "]"
            + "  closeCount=" + juce::String(audioCloseCount_));
    }
}

void MainComponent::changeListenerCallback(juce::ChangeBroadcaster* /*source*/)
{
    // Snapshot du setup courant — permet de détecter un restart (config changée)
    juce::AudioDeviceManager::AudioDeviceSetup newSetup;
    deviceManager.getAudioDeviceSetup(newSetup);

    auto* dev = deviceManager.getCurrentAudioDevice();

    // Pseudo-UID : outputDeviceName@typeName — stable tant que le device ne change pas
    const juce::String uid = dev
        ? (newSetup.outputDeviceName + "@" + dev->getTypeName())
        : "(null)";

    // Détecter si c'est un restart (setup a changé depuis la dernière notification)
    const bool isRestart = lastKnownSetup_.outputDeviceName.isNotEmpty()
                        && (newSetup.outputDeviceName != lastKnownSetup_.outputDeviceName
                            || newSetup.sampleRate    != lastKnownSetup_.sampleRate
                            || newSetup.bufferSize    != lastKnownSetup_.bufferSize
                            || newSetup.outputChannels != lastKnownSetup_.outputChannels);

    const juce::String event = isRestart ? "RESTART" : "changed";

    if (dev)
    {
        const auto outCh = dev->getActiveOutputChannels();
        juce::String chList;
        const int highBit = outCh.getHighestBit();
        for (int b = 0; b <= highBit; ++b)
            if (outCh[b]) chList += juce::String(b) + " ";

        juce::Logger::writeToLog(
            "[AUDIO_DEVICE] " + event
            + "  uid=\"" + uid + "\""
            + "  sr=" + juce::String(dev->getCurrentSampleRate(), 0)
            + "  buf=" + juce::String(dev->getCurrentBufferSizeSamples())
            + "  activeOutMask=0x" + juce::String::toHexString(static_cast<int>(outCh.toInteger()))
            + "  nCh=" + juce::String(outCh.countNumberOfSetBits())
            + "  chIdx=[" + chList.trimEnd() + "]"
            + "  openCount=" + juce::String(audioOpenCount_)
            + "  closeCount=" + juce::String(audioCloseCount_));

        if (isRestart)
            juce::Logger::writeToLog(
                "[AUDIO_DEVICE] RESTART detail"
                + juce::String("  prevDevice=\"") + lastKnownSetup_.outputDeviceName + "\""
                + "  prevSr=" + juce::String(lastKnownSetup_.sampleRate, 0)
                + "  prevBuf=" + juce::String(lastKnownSetup_.bufferSize)
                + "  prevOutMask=0x" + juce::String::toHexString(
                      static_cast<int>(lastKnownSetup_.outputChannels.toInteger())));
    }
    else
    {
        juce::Logger::writeToLog(
            "[AUDIO_DEVICE] " + event + " — device=null (closed)"
            + "  openCount=" + juce::String(audioOpenCount_)
            + "  closeCount=" + juce::String(audioCloseCount_));
    }

    lastKnownSetup_ = newSetup;
}

// Audio thread — avant facade_.processBlock(), qui avance le transport.
void MainComponent::renderMelodyAssistant(int numSamples) noexcept
{
    serumMidiBuffer_.clear();
    const auto mark = [](NoteMask& mask, int note, bool on)
    {
        auto& word = mask[static_cast<std::size_t>((note >> 6) & 1)];
        const auto bit = juce::uint64 { 1 } << (note & 63);
        if (on) word.fetch_or(bit, std::memory_order_relaxed);
        else    word.fetch_and(~bit, std::memory_order_relaxed);
    };
    const auto send = [this, &mark](int offset, bool on, int channel, int note, int velocity)
    {
        mark(notesOut_, note, on);
        serumMidiBuffer_.addEvent(
            on ? juce::MidiMessage::noteOn(channel, note, static_cast<juce::uint8>(velocity))
               : juce::MidiMessage::noteOff(channel, note),
            offset);
    };

    melodyAssistant_.beginBlock(send);
    for (const auto meta : synthMidiIn_)
    {
        const auto msg = meta.getMessage();
        if (msg.isNoteOnOrOff())
            mark(notesIn_, msg.getNoteNumber(), msg.isNoteOn());
        if (msg.isNoteOn())
            melodyAssistant_.noteOn(msg.getChannel(), msg.getNoteNumber(), msg.getVelocity(), send);
        else if (msg.isNoteOff())
            melodyAssistant_.noteOff(msg.getChannel(), msg.getNoteNumber(), send);
        else
        {
            if (msg.isAllNotesOff() || msg.isAllSoundOff())
                melodyAssistant_.releaseAll(send);
            serumMidiBuffer_.addEvent(msg, 0);
        }
    }
    melodyAssistant_.render(facade_.transportSnapshot(), facade_.getSwing(), numSamples, send);
}

void MainComponent::getNextAudioBlock(const juce::AudioSourceChannelInfo& bufferToFill)
{
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device == nullptr)
    {
        bufferToFill.clearActiveBufferRegion();
        return;
    }

    const int numSamples = bufferToFill.numSamples;
    const int numCh      = bufferToFill.buffer->getNumChannels();

    float* left = bufferToFill.buffer->getWritePointer(0, bufferToFill.startSample);

    // Compute input RMS before processing (for VU meter) — exponential smoothing
    {
        float sumSquares = 0.0f;
        for (int i = 0; i < numSamples; ++i)
            sumSquares += left[i] * left[i];
        const float rawRms = std::sqrt(sumSquares / static_cast<float>(numSamples));
        const float prev   = currentRmsLevel_.load(std::memory_order_relaxed);
        const float coeff  = (rawRms > prev) ? 0.3f : 0.05f;
        currentRmsLevel_.store(prev + coeff * (rawRms - prev),
                               std::memory_order_relaxed);
    }

    // Notes jouées (EWI ou clavier) → assistant mélodie → Serum
    synthMidiIn_.clear();
    midiManager_.consumeSynthMidi(synthMidiIn_, numSamples);
    renderMelodyAssistant(numSamples);

    // Capture l'entrée dry (EWI/sax) avant que le rendu V2 n'écrase le buffer.
    // Utilisée par facade_.processBlock comme bus d'entrée externe.
    if (static_cast<int>(v2InputScratchL_.size()) < numSamples)
    {
        v2InputScratchL_.assign(static_cast<size_t>(numSamples), 0.f);
        v2InputScratchR_.assign(static_cast<size_t>(numSamples), 0.f);
    }
    std::copy(left, left + numSamples, v2InputScratchL_.begin());
    if (numCh >= 2)
        std::copy(bufferToFill.buffer->getWritePointer(1, bufferToFill.startSample),
                  bufferToFill.buffer->getWritePointer(1, bufferToFill.startSample) + numSamples,
                  v2InputScratchR_.begin());
    else
        std::copy(left, left + numSamples, v2InputScratchR_.begin());

    serumHost_.processBlock(serumMidiBuffer_);

    if (numCh >= 2)
    {
        // ── Stereo path ───────────────────────────────────────────────────────
        float* right = bufferToFill.buffer->getWritePointer(1, bufferToFill.startSample);

        if (testToneActive_.load(std::memory_order_relaxed))
        {
            // ── TestTone 440 Hz : bypass moteur, écriture directe sur canaux 0/1 ──
            bufferToFill.clearActiveBufferRegion();
            const float step = juce::MathConstants<float>::twoPi * 440.f
                               / static_cast<float>(device->getCurrentSampleRate());
            for (int i = 0; i < numSamples; ++i)
            {
                const float s = 0.25f * std::sin(testTonePhase_);
                left[i]  = s;
                right[i] = s;
                testTonePhase_ += step;
                if (testTonePhase_ >= juce::MathConstants<float>::twoPi)
                    testTonePhase_ -= juce::MathConstants<float>::twoPi;
            }
            const int rem = testToneSamplesLeft_.fetch_sub(numSamples, std::memory_order_relaxed);
            if (rem <= numSamples)
            {
                testToneActive_.store(false, std::memory_order_relaxed);
                testToneLogged_.store(true,  std::memory_order_relaxed);
            }
        }
        else
        {
            // ── Serum gain rider (avant processStereo — Serum injecté dans la chaîne FX)
            const float* serumMixL = nullptr;
            const float* serumMixR = nullptr;
            float        serumMixGain = 0.f;
            if (serumHost_.isLoaded())
            {
                const auto& sb = serumHost_.getOutputBuffer();
                const float* sL = sb.getReadPointer(0);
                const float* sR = sb.getReadPointer(1);

                // Snapshot every 100 blocks for off-RT classification (timerCallback reads)
                if (++serumAnalysisCounter_ >= 100)
                {
                    serumAnalysisCounter_ = 0;
                    if (numSamples <= static_cast<int>(serumSnapBuf_.size()))
                    {
                        juce::SpinLock::ScopedTryLockType sl(serumSnapLock_);
                        if (sl.isLocked())
                        {
                            for (int i = 0; i < numSamples; ++i)
                                serumSnapBuf_[i] = (sL[i] + sR[i]) * 0.5f;
                            serumSnapReady_ = true;
                        }
                    }
                }

                // Measure Serum RMS this block — pour AutoMix duck temps réel
                float sumSq = 0.f;
                for (int i = 0; i < numSamples; ++i)
                    sumSq += (sL[i] * sL[i] + sR[i] * sR[i]) * 0.5f;
                const float serumRms = std::sqrt(sumSq / static_cast<float>(numSamples));

                // P0: suppression rider — un seul gain serumUserGain_ (magic mix), pas de EMA/duck mixRms
                facade_.setSerumContext(serumRms, serumMixFeatures_.spectralCentroid,
                                        serumMixFeatures_.midFrac, serumMixFeatures_.highFrac,
                                        serumContentTypeForMix(), serumHost_.isLoaded());
                const float g = serumUserGain_.load(std::memory_order_relaxed);

                // Garder les pointeurs pour le bus Serum du moteur V2.
                serumMixL = sL;
                serumMixR = sR;
                serumMixGain = g;
            }

            facade_.processBlock(left, right, numSamples,
                                 v2InputScratchL_.data(), v2InputScratchR_.data(),
                                 serumMixL, serumMixR, serumMixGain);

            // Startup fade-in 80ms anti-burst (lancement + changement device)
            {
                int fadeLeft = startupFadeLeft_.load(std::memory_order_relaxed);
                if (fadeLeft > 0) {
                    for (int i = 0; i < numSamples; ++i) {
                        const float f = 1.f - std::max(0.f, (fadeLeft - i) / (float)fadeLeft);
                        left[i] *= f; right[i] *= f;
                    }
                    fadeLeft = std::max(0, fadeLeft - numSamples);
                    startupFadeLeft_.store(fadeLeft, std::memory_order_relaxed);
                }
            }
            // Apply master output gain to both channels
            const float outGain = outputGain_.load(std::memory_order_relaxed);
            if (outGain != 1.0f)
                for (int i = 0; i < numSamples; ++i)
                {
                    left [i] *= outGain;
                    right[i] *= outGain;
                }

            // Copy right to any additional channels (surround)
            for (int ch = 2; ch < numCh; ++ch)
                bufferToFill.buffer->copyFrom(ch, bufferToFill.startSample,
                                              *bufferToFill.buffer, 1,
                                              bufferToFill.startSample, numSamples);
            // Tap for DAW-direct recording (post-limiter, post-gain = ce qui est entendu)
            if (recorder_.isRecording())
                recorder_.push(left, right, numSamples);
        }

        // Output RMS on left channel
        {
            float sumSquares = 0.0f;
            for (int i = 0; i < numSamples; ++i)
                sumSquares += left[i] * left[i];
            const float rawRms = std::sqrt(sumSquares / static_cast<float>(numSamples));
            const float prev   = currentOutputRmsLevel_.load(std::memory_order_relaxed);
            const float coeff  = (rawRms > prev) ? 0.3f : 0.05f;
            currentOutputRmsLevel_.store(prev + coeff * (rawRms - prev),
                                         std::memory_order_relaxed);
        }
    }
    else
    {
        // ── Mono fallback path ────────────────────────────────────────────────
        if (testToneActive_.load(std::memory_order_relaxed))
        {
            bufferToFill.clearActiveBufferRegion();
            const float step = juce::MathConstants<float>::twoPi * 440.f
                               / static_cast<float>(device->getCurrentSampleRate());
            for (int i = 0; i < numSamples; ++i)
            {
                left[i] = 0.25f * std::sin(testTonePhase_);
                testTonePhase_ += step;
                if (testTonePhase_ >= juce::MathConstants<float>::twoPi)
                    testTonePhase_ -= juce::MathConstants<float>::twoPi;
            }
            const int rem = testToneSamplesLeft_.fetch_sub(numSamples, std::memory_order_relaxed);
            if (rem <= numSamples)
            {
                testToneActive_.store(false, std::memory_order_relaxed);
                testToneLogged_.store(true,  std::memory_order_relaxed);
            }
        }
        else
        {
            // Bus Serum (même gain rider que le chemin stéréo) → rendu par le graphe,
            // qui applique aussi le MasterLimiter en interne.
            const float* serumL = nullptr;
            const float* serumR = nullptr;
            float        serumGain = 0.f;
            if (serumHost_.isLoaded())
            {
                const auto& sb = serumHost_.getOutputBuffer();
                serumL = sb.getReadPointer(0);
                serumR = sb.getReadPointer(1);
                serumGain = serumUserGain_.load(std::memory_order_relaxed);
            }
            facade_.processBlock(left, left, numSamples,
                                 v2InputScratchL_.data(), v2InputScratchR_.data(),
                                 serumL, serumR, serumGain);

            { int fadeLeft = startupFadeLeft_.load(std::memory_order_relaxed);
              if (fadeLeft > 0) { for(int i=0;i<numSamples;++i){ float f=1.f - std::max(0.f, (fadeLeft - i)/(float)fadeLeft); left[i]*=f; } fadeLeft=std::max(0,fadeLeft-numSamples); startupFadeLeft_.store(fadeLeft,std::memory_order_relaxed); } }
            const float outGain = outputGain_.load(std::memory_order_relaxed);
            if (outGain != 1.0f)
                for (int i = 0; i < numSamples; ++i)
                    left[i] *= outGain;
            if (recorder_.isRecording())
                recorder_.push(left, left, numSamples);
        }

        // Compute Output RMS
        {
            float sumSquares = 0.0f;
            for (int i = 0; i < numSamples; ++i)
                sumSquares += left[i] * left[i];
            const float rawRms = std::sqrt(sumSquares / static_cast<float>(numSamples));
            const float prev   = currentOutputRmsLevel_.load(std::memory_order_relaxed);
            const float coeff  = (rawRms > prev) ? 0.3f : 0.05f;
            currentOutputRmsLevel_.store(prev + coeff * (rawRms - prev),
                                         std::memory_order_relaxed);
        }
    }

    // ── Diag post-device : peak max par canal de sortie (debug uniquement) ──────
#if JUCE_DEBUG
    {
        const int n = std::min(numCh, static_cast<int>(kMaxDiagOutCh));
        for (int ch = 0; ch < n; ++ch)
        {
            const float* p = bufferToFill.buffer->getReadPointer(ch, bufferToFill.startSample);
            float pk = 0.f;
            for (int i = 0; i < numSamples; ++i) pk = std::max(pk, std::abs(p[i]));
            float prev = diagOutPeak_[ch].load(std::memory_order_relaxed);
            while (pk > prev &&
                   !diagOutPeak_[ch].compare_exchange_weak(
                       prev, pk, std::memory_order_relaxed, std::memory_order_relaxed)) {}
        }
    }
#endif
}

void MainComponent::releaseResources()
{
    ++audioCloseCount_;
    serumHost_.setProcessingEnabled(false);
    facade_.stopMixThread();
    facade_.releaseResources();
    if (recorder_.isRecording())
        recorder_.stopRecording(); // évite fichier tronqué sur changement device/fermeture
    juce::Logger::writeToLog("[AUDIO_DEVICE] releaseResources #" + juce::String(audioCloseCount_)
        + "  openCount=" + juce::String(audioOpenCount_));
}

void MainComponent::loadSerumPlugin(const juce::String& vst3Path)
{
    // Second clic sur SERUM : recharger détruirait le plugin sous sa fenêtre ouverte.
    if (serumHost_.isLoaded())
    {
        openSerumEditor();
        return;
    }

    jassert(currentSampleRate_ > 0 && currentBufferSize_ > 0);
    if (currentSampleRate_ == 0.0)
    {
        juce::NativeMessageBox::showMessageBoxAsync(
            juce::MessageBoxIconType::WarningIcon, "Serum",
            "Démarre le moteur audio avant de charger un VST3.", this);
        return;
    }
    juce::String err;
    if (serumHost_.load(vst3Path, currentSampleRate_, currentBufferSize_, &err))
    {
        serumStatusLabel_.setText(serumHost_.getPluginName(), juce::dontSendNotification);
        const int latency = serumHost_.getLatencySamples();
        juce::Logger::writeToLog("Serum latency: " + juce::String(latency) + " samples ("
            + juce::String(latency * 1000.0 / currentSampleRate_, 1) + " ms)"
            + (latency > 0 ? " — no compensation" : ""));
        // v18 deferred restore — applyProjectData couldn’t (host not loaded at that time)
        // Toujours AVANT d'ouvrir la fenêtre : voir restoreSerumState().
        const auto& sc = sceneStore_.getScene(facade_.currentSceneIdx());
        restoreSerumState(sc.serumState);
        openSerumEditor();
        if (!sc.serumPresetName.empty()) {
            currentPresetName_ = juce::String(sc.serumPresetName);
            serumHost_.setPresetNameManual(currentPresetName_);
        } else {
            serumHost_.clearManualPresetName();
        }
        if (!serumZone_.isEmpty()) repaint(serumZone_);
    }
    else
    {
        const juce::String msg = err.isEmpty() ? "Echec inconnu" : err;
        serumStatusLabel_.setText(msg, juce::dontSendNotification);
        juce::NativeMessageBox::showMessageBoxAsync(
            juce::MessageBoxIconType::WarningIcon, "Serum — echec chargement", msg, this);
    }
}

// Serum 2.0.23 plante en dessinant sa fenêtre (pointeur nul) quand un projet est
// chargé : l'état était remplacé sous une fenêtre déjà ouverte. On ferme donc la
// fenêtre avant setState, puis on la rouvre au même endroit.
void MainComponent::restoreSerumState(const std::string& base64State)
{
    if (base64State.empty() || !serumHost_.isLoaded()) return;

    juce::MemoryBlock wanted;
    if (!wanted.fromBase64Encoding(juce::String(base64State)))
    {
        juce::Logger::writeToLog("Serum state decode failed");
        return;
    }

    // Déjà le bon état (scènes qui partagent un preset) : ne rien interrompre.
    juce::MemoryBlock current;
    serumHost_.getState(current);
    if (current == wanted) return;

    const bool wasOpen  = serumEditorWindow_ != nullptr;
    const auto position = wasOpen ? serumEditorWindow_->getPosition() : juce::Point<int>();
    serumEditorWindow_.reset();

    serumHost_.setState(wanted.getData(), static_cast<int>(wanted.getSize()));

    if (wasOpen)
    {
        openSerumEditor();
        if (serumEditorWindow_ != nullptr)
            serumEditorWindow_->setTopLeftPosition(position);
    }
}

void MainComponent::openSerumEditor()
{
    if (!serumHost_.isLoaded()) return;

    if (serumEditorWindow_ != nullptr)
    {
        serumEditorWindow_->toFront(true);
        return;
    }

    auto* editor = serumHost_.createEditor();
    if (editor == nullptr) return;

    serumEditorWindow_ = std::make_unique<SampleEditorWindow>(
        serumHost_.getPluginName(), juce::Colours::black);
    serumEditorWindow_->onClose = [this] { serumEditorWindow_.reset(); };
    serumEditorWindow_->setContentOwned(editor, true);
    serumEditorWindow_->setResizable(true, false);
    serumEditorWindow_->setUsingNativeTitleBar(true);
    serumEditorWindow_->centreWithSize(editor->getWidth(), editor->getHeight());
    serumEditorWindow_->setVisible(true);
    serumEditorWindow_->toFront(true);
}

//==============================================================================
// GUI
//==============================================================================

void MainComponent::ensureGrainNoise(int w, int h)
{
    if (grainNoiseImage_.isValid()
        && grainNoiseImage_.getWidth()  == w
        && grainNoiseImage_.getHeight() == h)
        return;

    grainNoiseImage_ = juce::Image(juce::Image::ARGB, w, h, true);
    juce::Graphics gi(grainNoiseImage_);
    juce::Random rng(42);
    gi.setColour(juce::Colours::white.withAlpha(0.012f));
    for (int i = 0; i < 800; ++i)
    {
        const float gx = rng.nextFloat() * static_cast<float>(w);
        const float gy = rng.nextFloat() * static_cast<float>(h);
        gi.fillRect(gx, gy, 1.5f, 1.5f);
    }
}

void MainComponent::mouseDown(const juce::MouseEvent& e)
{
    if (serumZone_.isEmpty() || !serumZone_.contains(e.getPosition()) || !serumHost_.isLoaded())
        return;

    auto* aw = new juce::AlertWindow("Nom du preset Serum",
                                     "Entrez le nom du preset :",
                                     juce::MessageBoxIconType::NoIcon);
    aw->addTextEditor("name", currentPresetName_, "Nom :");
    aw->addButton("OK",     1, juce::KeyPress(juce::KeyPress::returnKey));
    aw->addButton("Annuler", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    aw->enterModalState(true,
        juce::ModalCallbackFunction::create(
            [this, aw](int result)
            {
                if (result == 1)
                {
                    const auto name = aw->getTextEditorContents("name").trim();
                    if (name.isNotEmpty())
                        serumHost_.setPresetNameManual(name);
                    else
                        serumHost_.clearManualPresetName();
                    currentPresetName_ = name;
                    sceneStore_.getScene(facade_.currentSceneIdx()).serumPresetName =
                        name.toStdString();
                    if (!serumZone_.isEmpty()) repaint(serumZone_);
                }
                delete aw;
            }));
}

void MainComponent::mouseDoubleClick(const juce::MouseEvent& /*e*/)
{
    if (auto* peer = getPeer())
        peer->setFullScreen(!peer->isFullScreen());
}

void MainComponent::paint(juce::Graphics& g)
{
    const int W = getWidth();
    const int H = getHeight();
    static constexpr int kSidebarW = 264;
    static constexpr int kHeaderH  = 48;
    static constexpr int kStatusH  = 24;
    const int sidebarX = W - kSidebarW;

    g.fillAll(ui::SaxFXColours::background);

    // ── Top header bar ────────────────────────────────────────────────────────
    {
        g.setColour(juce::Colour(0xFF0A1520));
        g.fillRect(0, 0, W, kHeaderH);
        g.setColour(ui::SaxFXColours::cardBorder);
        g.fillRect(0, kHeaderH - 1, W, 1);

        // Logo
        if (logoImage_.isValid())
        {
            const int logoSize = kHeaderH - 10;
            g.drawImageWithin(logoImage_, 10, 5, logoSize, logoSize,
                juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);
        }

        // Titre "DubEngine"
        const int titleX = logoImage_.isValid() ? kHeaderH + 6 : 16;
        g.setColour(ui::SaxFXColours::aiBadge);
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(15.f).withStyle("Bold")));
        g.drawText("DubEngine", titleX, 0, 160, kHeaderH, juce::Justification::centredLeft);

        // Indicateur autosave (fade sur 4 s)
        if (autosaveFadeTimer_ > 0)
        {
            const float alpha = juce::jmin(1.f, autosaveFadeTimer_ / 30.f) * 0.60f;
            g.setColour(ui::SaxFXColours::vuLow.withAlpha(alpha));
            g.setFont(juce::Font(juce::FontOptions{}.withHeight(9.f)));
            g.drawText("AUTOSAVED", 292, 0, 90, kHeaderH, juce::Justification::centredLeft);
        }
    }

    // ── Sidebar background ────────────────────────────────────────────────────
    {
        juce::ColourGradient sbGrad(juce::Colour(0xFF101F2B), static_cast<float>(sidebarX), 0.f,
                                    juce::Colour(0xFF070E14), static_cast<float>(sidebarX), static_cast<float>(H), false);
        g.setGradientFill(sbGrad);
        g.fillRect(sidebarX, 0, kSidebarW, H);
    }
    g.setColour(ui::SaxFXColours::cardBorder);
    g.fillRect(sidebarX, 0, 1, H);

    // ── Sidebar: "MASTER CLOCK" label ─────────────────────────────────────────
    {
        g.setColour(ui::SaxFXColours::textSecondary);
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(8.5f)));
        g.drawText("MASTER CLOCK", sidebarX, kHeaderH + 10, kSidebarW, 12,
                   juce::Justification::centred);
    }

    // ── Sidebar: VU meters (L / R segmented bars) ────────────────────────────
    {
        const float normIn  = juce::jlimit(0.f, 1.f, juce::jmap(cachedDbIn_,  -60.f, 0.f, 0.f, 1.f));
        const float normOut = juce::jlimit(0.f, 1.f, juce::jmap(cachedDbOut_, -60.f, 0.f, 0.f, 1.f));

        // Centered pair of meters
        static constexpr int vuW = 16;
        static constexpr int vuH = 160;
        static constexpr int vuGap = 28;
        const int vuY  = kHeaderH + 140;  // below BPM display + TAP button
        const int vuLX = sidebarX + (kSidebarW - vuW * 2 - vuGap) / 2;
        const int vuRX = vuLX + vuW + vuGap;

        const int meters[2][3] = { {vuLX, vuH, 0}, {vuRX, vuH, 1} };
        const float norms[2]   = { normIn, normOut };
        const juce::String labels[2] = { "LEFT", "RIGHT" };

        for (int m = 0; m < 2; ++m)
        {
            const int mx    = meters[m][0];
            const float norm = norms[m];

            // Track background
            g.setColour(ui::SaxFXColours::bgInput);
            g.fillRoundedRectangle(static_cast<float>(mx), static_cast<float>(vuY),
                                   static_cast<float>(vuW), static_cast<float>(vuH), 2.f);

            const float filled  = static_cast<float>(vuH) * norm;
            const float seg1End = static_cast<float>(vuH) * 0.60f;
            const float seg2End = static_cast<float>(vuH) * 0.85f;

            if (filled > 0.f)
            {
                const float h1 = juce::jmin(filled, seg1End);
                g.setColour(ui::SaxFXColours::vuLow.withAlpha(0.90f));
                g.fillRoundedRectangle(static_cast<float>(mx),
                                       static_cast<float>(vuY + vuH) - h1,
                                       static_cast<float>(vuW), h1, 3.f);
            }
            if (filled > seg1End)
            {
                const float h2 = juce::jmin(filled - seg1End, seg2End - seg1End);
                g.setColour(ui::SaxFXColours::vuMid.withAlpha(0.94f));
                g.fillRoundedRectangle(static_cast<float>(mx),
                                       static_cast<float>(vuY + vuH) - seg1End - h2,
                                       static_cast<float>(vuW), h2, 3.f);
            }
            if (filled > seg2End)
            {
                const float h3 = filled - seg2End;
                g.setColour(ui::SaxFXColours::vuHigh.withAlpha(0.97f));
                g.fillRoundedRectangle(static_cast<float>(mx),
                                       static_cast<float>(vuY + vuH) - seg2End - h3,
                                       static_cast<float>(vuW), h3, 3.f);
            }
            // Label
            g.setColour(ui::SaxFXColours::textSecondary.withAlpha(0.60f));
            g.setFont(juce::Font(juce::FontOptions{}.withHeight(8.f)));
            g.drawText(labels[m], mx - 4, vuY + vuH + 4, vuW + 8, 10,
                       juce::Justification::centred);
        }
    }

    // ── Sidebar separator before transport ────────────────────────────────────
    {
        const int sepY = kHeaderH + 326;
        g.setColour(ui::SaxFXColours::cardBorder);
        g.fillRect(sidebarX + 12, sepY, kSidebarW - 24, 1);
    }

    // ── Section headers in sidebar ────────────────────────────────────────────
    {
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(8.f)));
        g.setColour(ui::SaxFXColours::textSecondary.withAlpha(0.50f));

        g.drawText("TRANSPORT", sidebarX + 12, kHeaderH + 329, kSidebarW - 24, 10,
                   juce::Justification::centredLeft);

        // Label KEY — miroir de resized() (yFlow = kHeaderH+487)
        g.drawText("KEY", sidebarX + 12, kHeaderH + 476, kSidebarW - 24, 10,
                   juce::Justification::centredLeft);

        // EWI SYNTH section (yFlow after PLAY = kHeaderH+575)
        g.drawText("EWI SYNTH",  sidebarX + 12, kHeaderH + 575, kSidebarW - 24, 10,
                   juce::Justification::centredLeft);
        g.drawText("EWI DEVICE", sidebarX + 12, kHeaderH + 629, kSidebarW - 24, 10,
                   juce::Justification::centredLeft);
    }

    // ── Panel preset Serum (moitié gauche de la zone info musicale) ──────────
    if (!serumZone_.isEmpty())
    {
        using namespace ui::SaxFXColours;
        const auto zone = serumZone_.toFloat();

        // Card dark satin
        g.setColour(ui::SaxFXColours::bgInput);
        g.fillRoundedRectangle(zone, 6.f);
        g.setColour(ui::SaxFXColours::neonCyan.withAlpha(0.36f));
        g.drawRoundedRectangle(zone.reduced(0.5f), 6.f, 1.f);

        // Label "SERUM"
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(8.f)));
        g.setColour(textSecondary.withAlpha(0.50f));
        g.drawText("SERUM",
                   serumZone_.getX() + 10, serumZone_.getY() + 6,
                   serumZone_.getWidth() - 20, 10,
                   juce::Justification::centredLeft);

        const bool pluginLoaded = serumHost_.isLoaded();

        // Nom du preset centré verticalement dans la zone
        const int presetAreaY  = serumZone_.getY() + 22;
        const int presetAreaH  = keyboard_.getY() - presetAreaY - 4;
        const int presetAreaX  = serumZone_.getX() + 16;
        const int presetAreaW  = serumZone_.getWidth() - 32;

        if (!pluginLoaded)
        {
            g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.f).withStyle("Italic")));
            g.setColour(textSecondary.withAlpha(0.35f));
            g.drawText("— charger Serum —",
                       presetAreaX, presetAreaY, presetAreaW, presetAreaH,
                       juce::Justification::centred);
        }
        else
        {
            const bool isFallback = currentPresetName_ == serumHost_.getPluginName()
                                    || currentPresetName_.isEmpty();
            if (isFallback)
            {
                g.setFont(juce::Font(juce::FontOptions{}.withHeight(11.f).withStyle("Italic")));
                g.setColour(textSecondary.withAlpha(0.45f));
                g.drawText("cliquer pour nommer\nce preset",
                           presetAreaX, presetAreaY, presetAreaW, presetAreaH,
                           juce::Justification::centred);
            }
            else
            {
                g.setFont(juce::Font(juce::FontOptions{}.withHeight(22.f).withStyle("Bold")));
                g.setColour(aiBadge);
                g.drawFittedText(currentPresetName_,
                                 presetAreaX, presetAreaY, presetAreaW, presetAreaH,
                                 juce::Justification::centred, 3, 0.8f);
            }
        }

        // Séparateur entre les deux panels
        g.setColour(cardBorder);
        g.fillRect(serumZone_.getRight() + 4, serumZone_.getY() + 8, 1, serumZone_.getHeight() - 16);
    }

    // ── Bottom status bar ─────────────────────────────────────────────────────
    {
        const int statusY = H - kStatusH;
        const int statusW = sidebarX;

        g.setColour(ui::SaxFXColours::background);
        g.fillRect(0, statusY, statusW, kStatusH);
        g.setColour(ui::SaxFXColours::cardBorder);
        g.fillRect(0, statusY, statusW, 1);

        // Status LED
        const juce::Colour ledCol = pipelineActive_ ? ui::SaxFXColours::neonCyan
                                                    : juce::Colours::orange;
        g.setColour(ledCol.withAlpha(0.35f));
        g.fillEllipse(10.f, static_cast<float>(statusY + kStatusH / 2 - 5), 10.f, 10.f);
        g.setColour(ledCol);
        g.fillEllipse(12.f, static_cast<float>(statusY + kStatusH / 2 - 3), 6.f, 6.f);

        g.setFont(juce::Font(juce::FontOptions{}.withHeight(9.f).withStyle("Bold")));
        g.setColour(ui::SaxFXColours::textPrimary.withAlpha(0.40f));
        g.drawText("INPUT SIGNAL: STABLE", 24, statusY, 200, kStatusH,
                   juce::Justification::centredLeft);

        const auto bufStr = juce::String("BUFFER: ")
                          + juce::String(currentBufferSize_) + " SAMPLES";
        g.drawText(bufStr, 230, statusY, 200, kStatusH,
                   juce::Justification::centredLeft);

        g.setColour(ui::SaxFXColours::textPrimary.withAlpha(0.20f));
        g.drawText("DubEngine v0.1.0  fmt v" + juce::String(project::ProjectLoader::kFormatVersion),
                   statusW - 260, statusY, 250, kStatusH,
                   juce::Justification::centredRight);
    }

    // ── Grain noise overlay ───────────────────────────────────────────────────
    ensureGrainNoise(W, H);
    g.drawImageAt(grainNoiseImage_, 0, 0);

    // ── MIDI Learn panel background (drawn under children) ───────────────────
    if (midiLearnVisible_)
    {
        const auto pb = midiLearnPanel_.getBounds().toFloat();
        g.setColour(juce::Colour(0xF2141414));
        g.fillRoundedRectangle(pb, 6.f);
        g.setColour(ui::SaxFXColours::neonCyan.withAlpha(0.72f));
        g.drawRoundedRectangle(pb, 6.f, 1.f);
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions{}.withHeight(10.f).withStyle("Bold")));
        g.drawText("MIDI LEARN", pb.withHeight(28.f), juce::Justification::centred);
    }
}

void MainComponent::resized()
{
    const int W = getWidth();
    const int H = getHeight();
    static constexpr int kSidebarW = 264;
    static constexpr int kHeaderH  = 48;
    static constexpr int kStatusH  = 24;
    static constexpr int kPad      = 8;
    const int sidebarX = W - kSidebarW;
    const int mainW    = sidebarX - 16;

    const int sbBtnW = kSidebarW - 24;
    const int sbBtnX = sidebarX + 12;

    // ── Bouton FILES dans le header ──────────────────────────────────────────
    filesMenuButton_.setBounds(222, (kHeaderH - 22) / 2, 64, 22);
    recBtn_.setBounds(300, (kHeaderH - 22) / 2, 70, 22);

    // ════════════════════════════════════════════════════════════════════════
    // SIDEBAR — unified top to bottom
    // ════════════════════════════════════════════════════════════════════════
    {
        // ── MASTER CLOCK section ─────────────────────────────────────────
        // "MASTER CLOCK" label drawn in paint() at kHeaderH+10
        // BPM large number
        sidebarBpmLabel_.setBounds(sidebarX, kHeaderH + 24, kSidebarW, 52);

        // TAP TEMPO button
        sidebarTapBtn_.setBounds(sbBtnX, kHeaderH + 82, sbBtnW, 34);

        // Main mix slider (slim fader, alongside VU meters)
        mainMixLabel_.setBounds(sidebarX, kHeaderH + 120, kSidebarW, 12);
        mainMixSlider_.setBounds(sidebarX + kSidebarW - 20, kHeaderH + 140, 14, 160);

        // VU meters drawn in paint() at kHeaderH+140

        sceneTrackResetBtn_ .setBounds(0, 0, 0, 0);

        // Info label
        infoLabel_.setBounds(sidebarX, kHeaderH + 308, kSidebarW, 10);

        // ── TRANSPORT section ────────────────────────────────────────────
        // Separator + label drawn in paint() at kHeaderH+326/329
        int y = kHeaderH + 338;
        sceneUpBtn_   .setBounds(sbBtnX, y, sbBtnW, 26); y += 28;
        sceneNumLabel_.setBounds(sbBtnX, y, sbBtnW, 18); y += 20;
        sceneDownBtn_        .setBounds(sbBtnX, y, sbBtnW, 26); y += 30;
        transitionStatusBar_ .setBounds(sbBtnX, y, sbBtnW, 22); y += 24;
        sceneResetBtn_       .setBounds(sbBtnX, y, sbBtnW, 22); // pleine largeur
        y += 25;
        sceneCopyBtn_.setBounds(sbBtnX, y, sbBtnW, 22);

        // ── Section sous COPY : KEY/MODE, PLAY, EWI, MIDI Learn, AutoMix ──
        // yFlow = kHeaderH + 338 + 28+20+30+24+25+22 = kHeaderH + 487
        int yFlow = kHeaderH + 487;

        const int halfW = sbBtnW / 2 - 2;

        // KEY + MODE
        masterKeyCombo_    .setBounds(sbBtnX,             yFlow, halfW, 26);
        masterKeyModeCombo_.setBounds(sbBtnX + halfW + 4, yFlow, halfW, 26);
        yFlow += 30;  // 26 + 4 gap

        // PLAY (50px)
        sidebarPlayBtn_.setBounds(sbBtnX, yFlow, sbBtnW, 50);
        yFlow += 58;  // 50 + 8 gap

        // ── EWI SYNTH section (labels drawn in paint()) ──────────────────────
        // "EWI SYNTH" header at yFlow (10px), then buttons 12px below
        {
            const int halfB = (sbBtnW - 4) / 2;
            serumLoadBtn_  .setBounds(sbBtnX,            yFlow + 12, halfB, 22);
            serumShowUiBtn_.setBounds(sbBtnX + halfB + 4, yFlow + 12, halfB, 22);
        }
        yFlow += 38; // 12+22+4
        serumStatusLabel_.setBounds(sbBtnX, yFlow,      sbBtnW, 12); yFlow += 16; // 12+4
        // "EWI DEVICE" header at yFlow (10px), then editor 10px below
        ewiDeviceEditor_ .setBounds(sbBtnX, yFlow + 10, sbBtnW, 20); yFlow += 38; // 10+20+8

        // MIDI Learn toggle button
        midiLearnBtn_.setBounds(sbBtnX, yFlow, sbBtnW, 22); yFlow += 26;

        // Badge AUTO MIX
        aiCloud_.setBounds(sbBtnX, yFlow, sbBtnW, 36);

    }

    // ════════════════════════════════════════════════════════════════════════
    // MAIN CONTENT AREA
    // ════════════════════════════════════════════════════════════════════════

    // ── Zone info musicale (preset Serum + portée gammes) ────────────────────
    static constexpr int kInfoZoneH = 180;
    static constexpr int kInfoZoneTop = kHeaderH + 8;
    const int halfW = (mainW - 8) / 2;

    // Panel gauche — preset Serum (dessiné dans paint(), bounds cachés ici)
    serumZone_ = { 16, kInfoZoneTop, halfW, kInfoZoneH };
    midiMonitorLabel_.setBounds(serumZone_.getX() + 60, serumZone_.getY() + 2,
                                serumZone_.getWidth() - 66, 20);
    // S'arrête au-dessus du titre "RHYTHM MATRIX", qui mord sur le bas de la zone.
    keyboard_.setBounds(serumZone_.getX() + 8, serumZone_.getBottom() - 100,
                        serumZone_.getWidth() - 16, 84);
    keyboard_.setKeyWidth(static_cast<float>(keyboard_.getWidth()) / 29.f);   // 29 touches blanches

    // Panel droit — portée musicale
    const int staffLeft = 16 + halfW + 8;
    const int comboW = (halfW - 4) / 2;
    scaleTypeCombo_.setBounds(staffLeft, kInfoZoneTop, comboW, 22);
    assistCombo_.setBounds(staffLeft + comboW + 4, kInfoZoneTop, halfW - comboW - 4, 22);
    scaleStaff_.setBounds(staffLeft, kInfoZoneTop + 26, halfW, kInfoZoneH - 26);

    // Step sequencer poussé sous la zone info
    const int seqTop = kInfoZoneTop + kInfoZoneH + 8;
    samplerLabel_.setBounds(16, seqTop - 20, 200, 16);
    stepSeqPanel_->setBounds(16, seqTop, mainW, H - seqTop - kStatusH - kPad);

    // MIDI Learn overlay panel (se superpose au step sequencer)
    {
        constexpr int kPanelW = 284;
        const int panelH = juce::jmin(H - seqTop - kStatusH - kPad,
                                      32 + midi::kNumTargets * 27 + 8);
        midiLearnPanel_.setBounds(16, seqTop, kPanelW, panelH);

        // Positionner les enfants (coordonnées locales au panneau)
        for (int i = 0; i < midi::kNumTargets; ++i)
        {
            const std::size_t si = static_cast<std::size_t>(i);
            const int y = 32 + i * 27;
            mlTargetLabels_[si].setBounds(8,   y, 114, 22);
            mlCcLabels_    [si].setBounds(124, y,  52, 22);
            mlLearnBtns_   [si].setBounds(178, y,  54, 22);
            mlClearBtns_   [si].setBounds(235, y,  26, 22);
        }
    }
}

void MainComponent::timerCallback()
{
    updateMidiMonitor();

    // ── MIDI Learn : consommer le dernier CC reçu ─────────────────────────────
    if (learningTarget_ >= 0)
    {
        const int cc = midiManager_.getLastCC();
        if (cc >= 0)
        {
            const std::size_t si = static_cast<std::size_t>(learningTarget_);
            auto& binding = midiLearnBindings_[si];
            binding.cc = cc;
            // Initialiser le smoothing à la valeur CC courante (évite le cold-start)
            targetSmoothed_[si] = binding.min
                + midiManager_.getCcValue(cc) * (binding.max - binding.min);
            stopLearning();
            updateMidiLearnUI();
        }
    }

    // ── Appliquer les mappings MIDI actifs ────────────────────────────────────
    applyMidiMappings();

    // ── Panic CC : footcontroller (CC configurable) + fallback CC#120/123 ────
    {
        const float ccVal = midiManager_.getCcValue(static_cast<int>(panicCC_));
        if (ccVal >= 0.5f && !panicArmed_)
        {
            panicArmed_ = true;
            triggerPanic();
        }
        else if (ccVal < 0.5f)
            panicArmed_ = false;

        if (midiManager_.getCcValue(120) >= 0.5f || midiManager_.getCcValue(123) >= 0.5f)
            triggerPanic();
    }

// ── Preset Serum : mise à jour 1×/s (~30 ticks) ──────────────────────────
    if (++presetNameTick_ >= 30)
    {
        presetNameTick_ = 0;
        const auto name = serumHost_.getCurrentPresetName();
        if (name.isNotEmpty() && !serumHost_.isPresetNameManual()
            && name != currentPresetName_)
        {
            currentPresetName_ = name;
            if (!serumZone_.isEmpty())
                repaint(serumZone_);
        }
    }

    // Autosave toutes les 60 s (30 fps × 60 s = 1800 ticks)
    if (++autosaveTick_ >= 1800)
    {
        autosaveTick_ = 0;
        doAutosave();
    }
    if (autosaveFadeTimer_ > 0)
        --autosaveFadeTimer_;

    // Transition de scène quantisée : appliquée à la fin du cycle du séquenceur
    if (facade_.pendingSceneIdx() >= 0
        && facade_.consumeSceneEnd())
    {
        const int target = facade_.consumePendingScene();
        if (target >= 0)
        {
            const bool isDirect = facade_.hasTransitionPlan() && facade_.transitionPlan().valid;
            const int oldIdx = facade_.currentSceneIdx();
            if (isDirect) {
                // DIRECT : index seul, applyScene fera early-return (pas de PCM/gain)
                facade_.setCurrentSceneIndexOnly(target);
                applyScene(target, oldIdx);
                facade_.clearTransitionPlan();
            } else {
                facade_.setCurrentScene(target);
                applyScene(target, oldIdx);
            }
            updateSceneLabel();
        }
    }

    // ── Rapport instrumentation silence (8 blocs post-play) ─────────────────
    if (facade_.diagIsReady()) {
        const auto d = facade_.diagReadAndClear();
        juce::Logger::writeToLog("[DIAG] === RAPPORT SILENCE (8 blocs post-play) ===");
        juce::Logger::writeToLog("[DIAG]   scene=" + juce::String(facade_.currentSceneIdx())
            + "  teState=" + juce::String(d.teState)
            + "  hasPend=" + juce::String((int)d.hasPending)
            + "  masterPeak=" + juce::String(d.masterPeak, 4)
            + "  pendingStops=" + juce::String(d.pendingStopSnapshot));
        for (int s = 0; s < 9; ++s) {
            juce::Logger::writeToLog("[DIAG]   slot" + juce::String(s)
                + "  gen=" + juce::String(d.generated[s])
                + "  hdl=" + juce::String(d.handled[s])
                + "  peak=" + juce::String(d.slotPeak[s], 4)
                + "  loaded=" + juce::String((int)d.loaded[s])
                + "  muted=" + juce::String((int)d.muted[s])
                + "  gain=" + juce::String(d.gain[s], 3)
                + "  autoMix=" + juce::String(d.autoMixGain[s], 3)
                + "  tgt=" + juce::String(d.autoMixTargetDb[s], 1) + "dB");
            if (d.generated[s] > 0) {
                juce::Logger::writeToLog("[DIAG]     pcm: frames=" + juce::String(d.pcmFrames[s])
                    + "  null=" + juce::String((int)d.pcmNull[s])
                    + "  maxAbs=" + juce::String(d.pcmMaxAbs[s], 4));
                juce::Logger::writeToLog("[DIAG]     voice: count=" + juce::String(d.voiceCount[s])
                    + "  releases=" + juce::String(d.releaseCount[s]));
                juce::Logger::writeToLog("[DIAG]     gain: param=" + juce::String(d.gain[s], 3)
                    + "  ramp=" + juce::String(d.rampValue[s], 4)
                    + "  eff=" + juce::String(d.effectiveGain[s], 4));
            }
        }
        juce::Logger::writeToLog("[DIAG] ==========================================");

        // ── Post-device peaks + info device ───────────────────────────────────
        {
            juce::String peakStr = "[DIAG]   outPeak:";
            for (int ch = 0; ch < kMaxDiagOutCh; ++ch)
                peakStr += " [" + juce::String(ch) + "]="
                         + juce::String(diagOutPeak_[ch].exchange(0.f, std::memory_order_relaxed), 4);
            juce::Logger::writeToLog(peakStr);

            if (auto* dev = deviceManager.getCurrentAudioDevice())
            {
                const auto outCh = dev->getActiveOutputChannels();
                juce::String chList;
                const int highBit = outCh.getHighestBit();
                for (int b = 0; b <= highBit; ++b)
                    if (outCh[b]) chList += juce::String(b) + " ";
                juce::Logger::writeToLog(
                    "[DIAG]   device=\"" + dev->getName() + "\""
                    + "  sr=" + juce::String(dev->getCurrentSampleRate(), 0)
                    + "  buf=" + juce::String(dev->getCurrentBufferSizeSamples())
                    + "  activeOutMask=0x" + juce::String::toHexString(
                          static_cast<int>(outCh.toInteger()))
                    + "  nCh=" + juce::String(outCh.countNumberOfSetBits())
                    + "  chIdx=[" + chList.trimEnd() + "]");
            }
        }
    }
    // ── TestTone post-log ─────────────────────────────────────────────────────
    if (testToneLogged_.exchange(false, std::memory_order_relaxed))
    {
        juce::String toneStr = "[DIAG]   testToneActive=1  outPeak:";
        for (int ch = 0; ch < kMaxDiagOutCh; ++ch)
            toneStr += " [" + juce::String(ch) + "]="
                     + juce::String(diagOutPeak_[ch].exchange(0.f, std::memory_order_relaxed), 4);
        juce::Logger::writeToLog(toneStr);
        if (auto* dev = deviceManager.getCurrentAudioDevice())
        {
            const auto outCh = dev->getActiveOutputChannels();
            juce::String chList;
            const int highBit = outCh.getHighestBit();
            for (int b = 0; b <= highBit; ++b)
                if (outCh[b]) chList += juce::String(b) + " ";
            juce::Logger::writeToLog(
                "[DIAG]   device=\"" + dev->getName() + "\""
                + "  sr=" + juce::String(dev->getCurrentSampleRate(), 0)
                + "  buf=" + juce::String(dev->getCurrentBufferSizeSamples())
                + "  activeOutMask=0x" + juce::String::toHexString(
                      static_cast<int>(outCh.toInteger()))
                + "  nCh=" + juce::String(outCh.countNumberOfSetBits())
                + "  chIdx=[" + chList.trimEnd() + "]");
        }
    }
    // ────────────────────────────────────────────────────────────────────────

    // Serum content classification — lock tenu uniquement pour la copie, pas pour extract()
    if (serumHost_.isLoaded())
    {
        {
            juce::SpinLock::ScopedTryLockType sl(serumSnapLock_);
            if (sl.isLocked() && serumSnapReady_ && !serumSnapBuf_.empty())
            {
                serumSnapReady_ = false;
                serumSnapCopy_ = serumSnapBuf_;
            }
        }
        if (!serumSnapCopy_.empty())
        {
            const auto feat = engine::analysis::FeatureExtractor::extract(serumSnapCopy_, currentSampleRate_);
            serumContentType_.store(feat.contentType, std::memory_order_relaxed);
            serumMixFeatures_ = feat;
            serumSnapCopy_.clear();
        }
    }

    // Crossfade entre scènes : le moteur V2 gère les fades de slots (GainRamps) ;
    // ici on n'a plus qu'une mini-rampe Serum (serumUserGain_ lue par le bus V2).
    if (serumGainRamp_.active)
    {
        serumGainRamp_.elapsedMs += 33;
        const float t = std::clamp(
            static_cast<float>(serumGainRamp_.elapsedMs)
            / static_cast<float>(serumGainRamp_.durationMs), 0.f, 1.f);
        const float g = serumGainRamp_.from
            + (serumGainRamp_.to - serumGainRamp_.from) * t;
        serumUserGain_.store(g, std::memory_order_relaxed);
        if (t >= 1.f)
            serumGainRamp_.active = false;
    }

    // Morphing PingPongDelay entre scènes (4 secondes)
    facade_.updateMorphing();
    if (facade_.isMorphing())
        applyDubDelayMorph(facade_.getMorphProgress());

    // Mise à jour état nuage IA
    if (facade_.isMagicBusy())
        aiCloud_.setState(ui::AutoMixBadge::State::Working);
    else if (facade_.isMagicActive())
        aiCloud_.setState(ui::AutoMixBadge::State::Active);
    else
        aiCloud_.setState(ui::AutoMixBadge::State::Disabled);

    // Sync play button text with sequencer state
    sidebarPlayBtn_.setButtonText(
        facade_.isPlaying()
            ? juce::CharPointer_UTF8("\xe2\x96\xa0")   // ■
            : juce::CharPointer_UTF8("\xe2\x96\xb6"));  // ▶

    // U2 — Précalcul des niveaux VU en dB (évite gainToDecibels dans paint())
    {
        const float rmsIn  = currentRmsLevel_.load(std::memory_order_relaxed);
        const float rmsOut = currentOutputRmsLevel_.load(std::memory_order_relaxed);
        cachedDbIn_  = juce::Decibels::gainToDecibels(rmsIn,  -60.f);
        cachedDbOut_ = juce::Decibels::gainToDecibels(rmsOut, -60.f);
        vuDirty_ = true;
    }

    // Repaint conditionnel
    if (vuDirty_ || mixStateDirty_)
    {
        vuDirty_ = mixStateDirty_ = false;
        repaint();
    }

    auto* device = deviceManager.getCurrentAudioDevice();
    pipelineActive_ = (device != nullptr);

    if (device != nullptr)
    {
        infoLabel_.setText(juce::String(static_cast<int>(currentSampleRate_)) + " Hz / " +
                               juce::String(currentBufferSize_) + " smp",
                           juce::dontSendNotification);

    }
    else
    {
        infoLabel_.setText("No audio device", juce::dontSendNotification);
    }
}

//==============================================================================
// MIDI Learn
//==============================================================================

void MainComponent::applyMidiMappings()
{
    for (int i = 0; i < midi::kNumTargets; ++i)
    {
        const auto& b = midiLearnBindings_[static_cast<std::size_t>(i)];
        if (b.cc < 0) continue;
        const float raw = midiManager_.getCcValue(b.cc);
        applyMappingValue(b.target, b.min + raw * (b.max - b.min));
    }
}

void MainComponent::applyMappingValue(midi::MappingTarget t, float rawValue)
{
    const std::size_t idx = static_cast<std::size_t>(t);
    targetSmoothed_[idx] += (rawValue - targetSmoothed_[idx]) * 0.1f;
    const float v = targetSmoothed_[idx];

    using MT = midi::MappingTarget;
    switch (t)
    {
    case MT::MasterMix:
        mainMixSlider_.setValue(v, juce::dontSendNotification);
        outputGain_.store(v, std::memory_order_relaxed);
        break;
    case MT::DubDelaySend:
        dubDelaySendSlider_.setValue(v, juce::dontSendNotification);
        facade_.delay().setSend(v);
        break;
    case MT::DubDelayWet:
        dubDelayWetSlider_.setValue(v, juce::dontSendNotification);
        if (std::abs(v - dubMidiLast_[0]) < 1e-4f) break;
        dubMidiLast_[0] = v;
        { auto& sc = editableSceneLevel(); sc.dubDelayWet = v; }
        facade_.delay().setWet(v);
        syncMirrorFrom(facade_.currentSceneIdx());
        break;
    case MT::DubDelayFeedback:
        dubDelayFeedbackSlider_.setValue(v * 0.95f, juce::dontSendNotification);
        if (std::abs(v * 0.95f - dubMidiLast_[1]) < 1e-4f) break;
        dubMidiLast_[1] = v * 0.95f;
        { auto& sc = editableSceneLevel(); sc.dubDelayFeedback = v * 0.95f; }
        facade_.delay().setFeedback(v * 0.95f);
        syncMirrorFrom(facade_.currentSceneIdx());
        break;
    case MT::SerumGain:
        serumUserGain_.store(v, std::memory_order_relaxed);
        {
            auto& sc = editableSceneLevel();
            sc.serumGain = v;
            sc.isSerumGainManual = true;
            syncMirrorFrom(facade_.currentSceneIdx());
        }
        break;
    case MT::Slot0Gain: case MT::Slot1Gain: case MT::Slot2Gain: case MT::Slot3Gain:
    case MT::Slot4Gain: case MT::Slot5Gain: case MT::Slot6Gain: case MT::Slot7Gain:
    {
        const int slot = static_cast<int>(t) - static_cast<int>(MT::Slot0Gain);
        facade_.setSlotGain(slot, v);
        {
            auto& sc = editableSceneSlot(slot);
            sc.slots[static_cast<std::size_t>(slot)].userGain = v;
            sc.isGainManual[static_cast<std::size_t>(slot)] = true;
            stepSeqPanel_->setSlotGainManual(slot, true);
            syncMirrorFrom(facade_.currentSceneIdx());
        }
        break;
    }
    case MT::DubDelayTone:
        dubDelayToneSlider_.setValue(v, juce::dontSendNotification);
        if (std::abs(v - dubMidiLast_[2]) < 1e-4f) break;
        dubMidiLast_[2] = v;
        { auto& sc = editableSceneLevel(); sc.dubDelayTone = v; }
        facade_.delay().setTone(v);
        syncMirrorFrom(facade_.currentSceneIdx());
        break;
    case MT::DubDelayDrive:
        dubDelayDriveSlider_.setValue(v, juce::dontSendNotification);
        if (std::abs(v - dubMidiLast_[3]) < 1e-4f) break;
        dubMidiLast_[3] = v;
        { auto& sc = editableSceneLevel(); sc.dubDelayDrive = v; }
        facade_.delay().setDrive(v);
        syncMirrorFrom(facade_.currentSceneIdx());
        break;
    case MT::DubDelayDiv:
    {
        const int d = static_cast<int>(v * 3.99f);
        dubDelayDivCombo_.setSelectedId(d + 1, juce::dontSendNotification);
        facade_.delay().setDiv(d);
        break;
    }
    case MT::DubDelayFreeze:
    {
        const bool freeze = v >= 0.5f;
        dubDelayFreezeBtn_.setToggleState(freeze, juce::dontSendNotification);
        facade_.delay().setFreeze(freeze);
        break;
    }
    default: break;
    }
}

void MainComponent::startLearning(int targetIdx)
{
    learningTarget_ = targetIdx;
    mlLearnBtns_[static_cast<std::size_t>(targetIdx)].setButtonText("...");
}

void MainComponent::stopLearning()
{
    if (learningTarget_ >= 0)
        mlLearnBtns_[static_cast<std::size_t>(learningTarget_)].setButtonText("LEARN");
    learningTarget_ = -1;
}

void MainComponent::clearMapping(int targetIdx)
{
    auto& b = midiLearnBindings_[static_cast<std::size_t>(targetIdx)];
    b.cc = -1;
    targetSmoothed_[static_cast<std::size_t>(targetIdx)] = 0.f;
    updateMidiLearnUI();
}

void MainComponent::updateMidiLearnUI()
{
    for (int i = 0; i < midi::kNumTargets; ++i)
    {
        const auto& b = midiLearnBindings_[static_cast<std::size_t>(i)];
        const juce::String label = (b.cc >= 0)
            ? ("CC " + juce::String(b.cc))
            : "--";
        mlCcLabels_[static_cast<std::size_t>(i)].setText(label, juce::dontSendNotification);
    }
}

//==============================================================================
// Scene management
//==============================================================================

void MainComponent::updateSidebarBpm(float bpm)
{
    sidebarBpmLabel_.setText(juce::String(bpm, 2),
                             juce::dontSendNotification);
}

void MainComponent::updateSceneLabel()
{
    const int idx = facade_.currentSceneIdx();
    sceneNumLabel_.setText("Scene " + juce::String(idx + 1) +
                           " / " + juce::String(kMaxScenes),
                           juce::dontSendNotification);
    transitionStatusBar_.setSelectedScene(idx);
}

void MainComponent::captureCurrentScene(CaptureReason reason)
{
    // Seuls UserAction et Save sont autorisés — jamais depuis navigateScene().
    // Steps et trackBarCounts sont la source de vérité dans SceneDefinition (onStepChanged/onTrackBarCountChanged).
    // Un appel nav écraserait filePaths/gains avec des valeurs stales du panel UI.
    jassert(reason == CaptureReason::UserAction || reason == CaptureReason::Save);
    juce::Logger::writeToLog("[CAPTURE] reason=" + juce::String(static_cast<int>(reason))
        + " scene=" + juce::String(facade_.currentSceneIdx()));

    auto& sc = sceneStore_.getScene(facade_.currentSceneIdx());
    sc.bpm  = facade_.getBpm();
    sc.used = true;
    for (int i = 0; i < 9; ++i)
    {
        const std::size_t idx  = static_cast<std::size_t>(i);
        if (!sc.slotOwnership[idx]) continue;   // PR3 : Inherit → pas d'écrasement depuis l'UI
        sc.slots[idx].filePath  = stepSeqPanel_->getSlotFilePath(i);
        sc.slots[idx].muted  = facade_.isSlotMuted(i);
        {
            const auto ms = facade_.getSlotMixState(i);
            sc.slots[idx].gain = ms.applied ? ms.gain : 1.0f;
        }
        // sc.slots[idx].userGain is maintained live by onVolumeChanged — do not overwrite here
        // delaySends (persisté .saxfx) : dérivé du rôle effectif V2 (les sends
        // temps réel sont pilotés par l'AutoMix V2 depuis les rôles).
        sc.slots[idx].delaySend =
            engine::AutoMixDub::roleStaticDelaySend(activeRoleForSlot(i));
        {
            const auto roleInfo = facade_.getSlotRoleInfo(i);
            sc.slots[idx].role = roleInfo.role;
            sc.slots[idx].isRoleManual = roleInfo.manual;
        }
        // steps et trackBarCounts sont maintenant mis à jour en temps réel
        // (onStepChanged, onTrackBarCountChanged) — ne pas écraser depuis writePatterns_.
    }
    sc.serumGain = serumUserGain_.load(std::memory_order_relaxed);

    // Capture Serum preset state and name for this scene
    if (serumHost_.isLoaded())
    {
        juce::MemoryBlock block;
        serumHost_.getState(block);
        if (!block.isEmpty())
            sc.serumState = block.toBase64Encoding().toStdString();
    }
    sc.serumPresetName = currentPresetName_.toStdString();

    if (sc.sceneOwned)
    {
        auto& dd = facade_.delay();
        sc.dubDelayFeedback = dd.getFeedback();
        sc.dubDelayWet      = dd.getWet();
        sc.dubDelayTone     = dd.getTone();
        sc.dubDelayDrive    = dd.getDrive();
    }

    // PR3 §7 : la capture est un geste d'écriture — push complet.
    // Ni le paste (:489) ni le Save (:996) ne font suivre un syncV2Scene ;
    // c'est donc ici que l'énergie et le miroir sont maintenus à jour.
    const int ci = facade_.currentSceneIdx();
    syncV2Scene(ci);

    // ── Instrumentation CAPTURE CRC ──────────────────────────────────────────
    {
        uint32_t capCRC = 0;
        for (int t = 0; t < 9; ++t)
            for (int s2 = 0; s2 < engine::kMaxSteps; ++s2)
                if (sc.steps[static_cast<std::size_t>(t)][static_cast<std::size_t>(s2)])
                    capCRC ^= static_cast<uint32_t>(t * 512u + static_cast<uint32_t>(s2) + 1u);
        juce::Logger::writeToLog("[DIAG] captureCurrentScene scene=" + juce::String(ci)
            + " capCRC=0x" + juce::String::toHexString(capCRC)
            + " used=" + juce::String((int)sc.used));
    }
    // ─────────────────────────────────────────────────────────────────────────
}

// ═══ Moteur V2 : sync des scènes (sceneStore_ → EngineFacade.sceneStore_) ════

engine::SlotRole MainComponent::activeRoleForSlot(int slot) const noexcept
{
    // Rôle analysé V2 (ImportPipeline, confiance ONNX ≥ 0.75) si fiable ;
    // sinon type effectif du mix V2 (dernier mix ou rôle courant du slot).
    return facade_.isSlotRoleReliable(slot) ? facade_.slotRole(slot)
                                            : v2RoleForSlot(slot);
}

engine::SlotRole MainComponent::v2RoleForSlot(int slot) const noexcept
{
    // Type effectif du mix V2 (dernier mix ou rôle courant du slot), puis
    // conversion vers SlotRole pour AutoMixDub / delay sends.
    using MT = engine::mix::MixContentType;
    static constexpr MT kDefaultTypes[9] = {
        MT::LOOP, MT::BASS, MT::KICK, MT::SNARE, MT::HIHAT,
        MT::PAD,  MT::SYNTH, MT::PERC, MT::LOOP,
    };
    const auto detected = (slot >= 0 && slot < 9)
        ? facade_.getDetectedType(slot) : MT::OTHER;
    const auto mt = (detected != MT::OTHER) ? detected : kDefaultTypes[slot];

    switch (mt) {
        case MT::KICK:  return engine::SlotRole::Kick;
        case MT::BASS:  return engine::SlotRole::Bass;
        case MT::SNARE: return engine::SlotRole::Snare;
        case MT::PAD:   return engine::SlotRole::Pad;
        case MT::SYNTH: return engine::SlotRole::Melodic;
        case MT::PERC:
        case MT::HIHAT: return engine::SlotRole::Perc;
        case MT::LOOP:
        case MT::OTHER:
        default:        return engine::SlotRole::Loop;
    }
}

void MainComponent::syncV2SceneImpl(int idx, bool keepActive) noexcept
{
    if (idx < 0 || idx >= kMaxScenes) return;

    const auto& raw = sceneStore_.getScene(idx);          // bpm, serum, ownership : par scène
    const auto  res = sceneStore_.resolveScene(idx);      // contenu résolu : slots + steps + barCounts
    const auto  lvl = sceneStore_.resolveSceneLevel(idx); // dub résolu (Lot B)
    auto&       es  = facade_.scene(idx);

    es.bpm         = raw.bpm;
    es.slotOwnership = raw.slotOwnership;   // appartient à la scène elle-même
    es.sceneOwned  = raw.sceneOwned;

    // used : aucun lecteur runtime après §E ; dérivé du résolu
    es.used = res.isUsedDerived();

    // Serum : jamais hérité — valeurs de la scène elle-même
    es.serumGain       = raw.serumGain;
    es.serumState      = raw.serumState;
    es.serumPresetName = raw.serumPresetName;

    // Dub : résolu (Lot B) — cible du morph moteur au commit
    es.dubDelayFeedback = lvl.feedback;
    es.dubDelayWet      = lvl.wet;
    es.dubDelayTone     = lvl.tone;
    es.dubDelayDrive    = lvl.drive;

    for (int i = 0; i < 9; ++i)
    {
        const auto  si  = static_cast<std::size_t>(i);
        const auto& r   = res.slots[si];
        auto&       cfg = es.slots[i];

        cfg.filePath     = r.filePath;
        cfg.mode         = r.mode;
        cfg.gain         = r.gain;
        cfg.userGain     = r.userGain;
        cfg.timeRatio    = r.timeRatio;
        cfg.loopBeats    = r.loopBeats;
        cfg.semitones    = r.semitones;
        cfg.trimStart    = r.trimStart;
        cfg.trimEnd      = r.trimEnd;
        cfg.delaySend    = r.delaySend;
        cfg.muted        = r.muted;
        cfg.isRoleManual = r.isRoleManual;
        // Rôle : cible = résolu (le rôle voyage avec le sample) ; fallback live si Unknown.
        // Courante (keepActive) : live seulement (état audio en cours de lecture).
        cfg.role = keepActive
            ? activeRoleForSlot(i)
            : (r.role != engine::SlotRole::Unknown ? r.role : activeRoleForSlot(i));

        if (!keepActive)
            cfg.active = res.slots[si].active;  // calculé par SceneStore::computeSlotActive
        // keepActive : cfg.active conservé (état audio live de la scène courante — §5)
    }

    es.steps             = res.steps;
    es.trackBarCounts    = res.trackBarCounts;
    es.playModeOverrides = res.playModeOverrides;

    // Énergie incluse ici (source = miroir qu'on vient d'écrire = résolu)
    facade_.setSceneEnergy(idx, engine::SceneEnergy::compute(es));
}

engine::SceneData& MainComponent::editableSceneSlot(int slot) noexcept
{
    const int i = facade_.currentSceneIdx();
    auto& sc = sceneStore_.getScene(i);
    if (slot >= 0 && slot < engine::kMaxSlots)
    {
        const auto si = static_cast<std::size_t>(slot);
        if (!sc.slotOwnership[si])
        {
            sceneStore_.materializeSlot(i, slot);
            juce::Logger::writeToLog("[INHERIT] materialize scene=" + juce::String(i)
                + " slot=" + juce::String(slot)
                + " empty=" + juce::String(sc.slots[si].filePath.empty() ? 1 : 0));
        }
    }
    sc.used = true;  // used=true même si vide : la barrière doit être sérialisée
    return sc;
}

engine::SceneData& MainComponent::editableSceneLevel() noexcept
{
    const int i = facade_.currentSceneIdx();
    auto& sc = sceneStore_.getScene(i);
    if (!sc.sceneOwned)
    {
        const auto lvl = sceneStore_.resolveSceneLevel(i);
        sc.sceneOwned       = true;
        sc.dubDelayFeedback = lvl.feedback;
        sc.dubDelayWet      = lvl.wet;
        sc.dubDelayTone     = lvl.tone;
        sc.dubDelayDrive    = lvl.drive;
        juce::Logger::writeToLog("[INHERIT] own scene=" + juce::String(i) + " dub");
    }
    sc.used = true;
    return sc;
}

void MainComponent::syncMirrorFrom(int fromScene) noexcept
{
    // COMPLET pour tous les sites d'écriture (§2 bis) : le geste a déjà mis à jour
    // le store — syncV2Scene recalcule active depuis les steps, y compris scène courante.
    const int last = engine::kMaxScenes - 1;
    juce::Logger::writeToLog("[INHERIT] push from=" + juce::String(juce::jmax(0, fromScene))
        + " to=" + juce::String(last));
    for (int i = juce::jmax(0, fromScene); i < engine::kMaxScenes; ++i)
        syncV2Scene(i);
#if JUCE_DEBUG
    jassert(mirrorMatchesStore(facade_.currentSceneIdx()));
#endif
}

#if JUCE_DEBUG
bool MainComponent::mirrorMatchesStore(int scene) const noexcept
{
    if (scene < 0 || scene >= engine::kMaxScenes) return true;
    const auto res = sceneStore_.resolveScene(scene);
    const auto lvl = sceneStore_.resolveSceneLevel(scene);
    const auto& es  = facade_.scene(scene);

    for (int i = 0; i < engine::kMaxSlots; ++i)
    {
        const auto si = static_cast<std::size_t>(i);
        const auto& r = res.slots[si];
        const auto& c = es.slots[i];
        if (c.filePath    != r.filePath)    return false;
        if (c.gain        != r.gain)        return false;
        if (c.userGain    != r.userGain)    return false;
        if (c.trimStart   != r.trimStart)   return false;
        if (c.trimEnd     != r.trimEnd)     return false;
        if (c.delaySend   != r.delaySend)   return false;
        if (c.muted       != r.muted)       return false;
        if (c.semitones   != r.semitones)   return false;
    }
    if (es.dubDelayFeedback != lvl.feedback) return false;
    if (es.dubDelayWet      != lvl.wet)      return false;
    if (es.dubDelayTone     != lvl.tone)     return false;
    if (es.dubDelayDrive    != lvl.drive)    return false;
    return true;
}
#endif

void MainComponent::syncV2Scene(int idx)     noexcept { syncV2SceneImpl(idx, false); }
void MainComponent::syncV2SceneLive(int idx) noexcept { syncV2SceneImpl(idx, true);  }

void MainComponent::syncV2Scenes() noexcept
{
    for (int i = 0; i < kMaxScenes; ++i)
        syncV2Scene(i);
}

// ═══ applyScene ══════════════════════════════════════════════════════════════

void MainComponent::applyScene(int idx, int fromIdx)
{
    // Capturer les gains cibles courants avant changement — point de départ du crossfade.
    // Lit slot.gain (target), pas gainSmoothed_ (audio-only) : précision suffisante.
    std::array<float, 9> gainsBeforeScene {};
    for (int i = 0; i < 9; ++i)
        gainsBeforeScene[i] = facade_.getSlotGain(i);
    const float serumGainBefore = serumUserGain_.load(std::memory_order_relaxed);

    // PR2 : sc = scène résolue — slots hérités prennent leur contenu de l'ancêtre Own.
    // Serum/bpm restent ceux de la scène elle-même (resolveScene ne les hérite pas).
    const auto sc = sceneStore_.resolveScene(idx);

    // ── Instrumentation CRC sources avant applyScene ─────────────────────────
    {
        // storeCRC : sc.steps direct depuis sceneStore_ MainComponent
        uint32_t storeCRC = 0;
        for (int t = 0; t < 9; ++t)
            for (int s2 = 0; s2 < engine::kMaxSteps; ++s2)
                if (sc.steps[static_cast<std::size_t>(t)][static_cast<std::size_t>(s2)])
                    storeCRC ^= static_cast<uint32_t>(t * 512u + static_cast<uint32_t>(s2) + 1u);

        // barCRC : trackBarCounts
        uint32_t barCRC = 0;
        for (int t = 0; t < 9; ++t)
            barCRC ^= static_cast<uint32_t>(sc.trackBarCounts[static_cast<std::size_t>(t)] * 17u
                                            + static_cast<uint32_t>(t) + 1u);

        // engineSceneCRC : facade_.scene(idx).steps (SceneStore côté moteur)
        const auto& es = facade_.scene(idx);
        uint32_t engineSceneCRC = 0;
        for (int t = 0; t < 9; ++t)
            for (int s2 = 0; s2 < engine::kMaxSteps; ++s2)
                if (es.steps[static_cast<std::size_t>(t)][static_cast<std::size_t>(s2)])
                    engineSceneCRC ^= static_cast<uint32_t>(t * 512u + static_cast<uint32_t>(s2) + 1u);

        // writePatternCRC : writePatterns_ via facade_.getStep() (séquenceur)
        uint32_t writePatternCRC = 0;
        for (int t = 0; t < 9; ++t)
            for (int s2 = 0; s2 < engine::kMaxSteps; ++s2)
                if (facade_.getStep(t, s2))
                    writePatternCRC ^= static_cast<uint32_t>(t * 512u + static_cast<uint32_t>(s2) + 1u);

        juce::Logger::writeToLog("[DIAG] SCENE_SOURCES idx=" + juce::String(idx)
            + " usedStored=" + juce::String((int)sc.used)
            + " usedDerived=" + juce::String((int)sc.isUsedDerived())
            + " storeCRC=0x" + juce::String::toHexString(storeCRC)
            + " barCRC=0x" + juce::String::toHexString(barCRC)
            + " engineSceneCRC=0x" + juce::String::toHexString(engineSceneCRC)
            + " writePatternCRC=0x" + juce::String::toHexString(writePatternCRC));
    }
    // ─────────────────────────────────────────────────────────────────────────
    // ── Diag barCount par track ───────────────────────────────────────────────
    for (int t = 0; t < 9; ++t)
        juce::Logger::writeToLog("[LEN] scene=" + juce::String(idx) + " track=" + juce::String(t)
            + " store=" + juce::String(sc.trackBarCounts[static_cast<std::size_t>(t)])
            + " mirror=" + juce::String(facade_.scene(idx).trackBarCounts[static_cast<std::size_t>(t)])
            + " write=" + juce::String(facade_.getTrackStepCount(t) / 16)
            + " playing=" + juce::String(facade_.getPlayingStepCount(t) / 16));
    // ─────────────────────────────────────────────────────────────────────────

    // DIRECT : audio déjà commité à T via plan (gains/modes/PCM/pattern). Le timer
    // ne refait aucune mutation audible — juste index + UI.
    // MAIS l'UI doit toujours refléter la SceneDefinition de la scène sélectionnée,
    // pas l'état runtime global (sinon B apparaît dans A).
    const bool isDirectCommit = facade_.hasTransitionPlan() && facade_.transitionPlan().valid && fromIdx != -1;
    if (isDirectCommit) {
        facade_.setCurrentSceneIndexOnly(idx);
        // Sync writePatterns_ vers la scène sélectionnée SANS toucher au triple-buffer audio
        // (le plan DIRECT a déjà commité le pattern à T — on ne redéclenche pas de flip).
        // Garantit que getStep() / captureCurrentScene() lisent les steps corrects ensuite.
        facade_.syncWritePatternsFromScene(idx);
        // Afficher la SceneDefinition sélectionnée, pas le RuntimeSlotState global.
        refreshSceneEditorFromDefinition(idx);
        return;
    }

    // Config V2 : sync sceneStore_ → EngineFacade SceneStore puis application au graphe
    // (gains, modes, semitones, rôles). setCurrentScene sert aussi de point
    // de départ pour requestTransition() lors des navigations en lecture.
    syncV2Scene(idx);
    facade_.setCurrentScene(idx);
    stepSeqPanel_->updateAllRoleStatus();
    {
        using MT = engine::mix::MixContentType;
        static constexpr MT kDefaultTypes[9] = {
            MT::LOOP, MT::BASS, MT::KICK, MT::SNARE, MT::HIHAT,
            MT::PAD, MT::SYNTH, MT::PERC, MT::LOOP,
        };
        for (int i = 0; i < 9; ++i)
        {
            const auto& sl    = sc.slots[static_cast<std::size_t>(i)];
            const bool loaded = !sl.filePath.empty();
            // Samples partagés entre scènes : préserver le tag si le fichier n'a pas changé.
            if (loaded && sl.filePath == stepSeqPanel_->getSlotFilePath(i))
                continue;
            const auto mt = (loaded && sl.role != engine::SlotRole::Unknown
                             && sl.role != engine::SlotRole::Fx)
                ? engine::roleToMixType(sl.role) : kDefaultTypes[i];
            stepSeqPanel_->setSlotContentType(i, loaded ? engine::mix::contentTypeName(mt) : "",
                                              loaded && sl.isRoleManual);
        }
    }

    if (!sc.isUsedDerived())
    {
        // Empty scene: clear step patterns, reset track widths and gains to unity
        for (int i = 0; i < 9; ++i)
        {
            stepSeqPanel_->setTrackStepCount(i, 16);
            for (int s = 0; s < 16; ++s)
                stepSeqPanel_->setStepState(i, s, false);
        }
        if (!facade_.hasPendingTransition())
            facade_.prepareStepBuffer(engine::StepBuf{});
        for (int i = 0; i < 9; ++i)
            facade_.setSlotGain(i, 1.0f);
        return;
    }

    // BPM is global (master clock) — not overridden by scene data

    // Sync writePatterns_ vers la nouvelle scène IMMÉDIATEMENT (sans flip audio).
    // Les appels suivants à refreshStepButtons() liront ainsi les steps corrects,
    // au lieu des steps stale de la scène précédente.
    facade_.syncWritePatternsFromScene(idx);

    // Track which slots got a new file — trim is already integrated in that case.
    std::array<bool, 9> loadedNewFile {};

    // Build the step buffer for the new scene (préparé atomiquement via double-buffer).
    engine::StepBuf nextStepBuf;

    // Reset scroll so setStepState() calls below are not filtered out by a stale offset
    stepSeqPanel_->resetViewToStart();

    // Restore samples, bar counts and step patterns
    for (int i = 0; i < 9; ++i)
    {
        const std::size_t sidx    = static_cast<std::size_t>(i);
        const int barCount        = sc.trackBarCounts[sidx];
        const int numSteps        = barCount * 16;
        const std::string& newPath     = sc.slots[i].filePath;
        const std::string  currentPath = stepSeqPanel_->getSlotFilePath(i);

        // Mettre à jour le step buffer local (sera préparé atomiquement après la boucle).
        nextStepBuf.trackStepCount[i] = numSteps;
        for (int s = 0; s < engine::kMaxSteps; ++s)
            nextStepBuf.steps[i][s] = sc.steps[sidx][static_cast<std::size_t>(s)];

        stepSeqPanel_->setTrackStepCount(i, numSteps);

        if (!newPath.empty() && newPath != currentPath)
        {
            // Nouveau fichier pour ce slot : chargement synchrone direct.
            // Le V2 est servi par facade_.importSampleAsync (async).
            loadSampleIntoSlot(i, newPath);
            loadedNewFile[static_cast<std::size_t>(i)] = true;
            stepSeqPanel_->setSlotFilePath(i, newPath);
        }
        else if (newPath.empty() && !currentPath.empty())
        {
            // Slot doit être vidé
            facade_.clearSlot(i);
            stepSeqPanel_->setSlotFilePath(i, "");
            stepSeqPanel_->setSlotWaveform(i, {});
        }
        else if (!newPath.empty())
        {
            // Même fichier déjà chargé : skip reload → pas de coupure audio.
            // Waveform absente si ce slot n'a jamais été affiché dans cette session UI.
            if (stepSeqPanel_->getSlotEnvelopeSize(i) == 0)
            {
                const int ts2 = sc.slots[sidx].trimStart;
                const int te2 = sc.slots[sidx].trimEnd;
                const engine::AssetId id2 = engine::assetIdFor(newPath, ts2, te2);
                juce::Component::SafePointer<MainComponent> safeThis2(this);
                waveformCache_.request(i, newPath, ts2, te2, id2,
                    [safeThis2](int s, std::vector<float> env) {
                        if (auto* mc = safeThis2.getComponent())
                            mc->stepSeqPanel_->setSlotWaveform(s, std::move(env));
                    });
            }
        }

        facade_.setSlotMuted(i, sc.slots[i].muted);
        // userGains est le seul contrôle de volume : sc.gains (calibration IA) y est déjà intégré
        // dès qu'onDone tourne (onDone écrit sc.userGains = ms.gain). On ne multiplie plus les deux
        // pour éviter que les gains IA très faibles (hihat 0.09, snare 0.22) n'écrasent le fader.
        // Fallback : si userGains est nul (projet pré-IA), garder le gain courant ou 0.5.
        const float targetGain = sc.slots[sidx].userGain > 0.001f
            ? sc.slots[sidx].userGain
            : (gainsBeforeScene[static_cast<std::size_t>(i)] > 0.001f
                ? gainsBeforeScene[static_cast<std::size_t>(i)]
                : 0.5f);
        facade_.setSlotGain          (i, targetGain);
        stepSeqPanel_->setSlotMuted  (i, sc.slots[i].muted);
        stepSeqPanel_->setSlotVolume (i, sc.slots[sidx].userGain);
        stepSeqPanel_->setSlotGainManual(i, sc.isGainManual[sidx]);
        stepSeqPanel_->setSlotPitchOffset(i, sc.slots[sidx].semitones);
        for (int s = 0; s < numSteps; ++s)
            stepSeqPanel_->setStepState(i, s, sc.steps[sidx][static_cast<std::size_t>(s)]);

        // v7 — re-appliquer le trim si défini pour ce slot/scène.
        // Seulement si même fichier : trim déjà intégré lors du chargement ci-dessus.
        if (!loadedNewFile[static_cast<std::size_t>(i)])
        {
        const int ts = sc.slots[sidx].trimStart;
            const int te = sc.slots[sidx].trimEnd;
            if (ts > 0 || te >= 0)
            {
                // Ne recharger que si le trim a changé depuis la dernière application.
                // Le snapshot peut être déjà tronqué : appliquer des coordonnées fichier
                // dessus produit un double-trim (le sample rétrécit à chaque navigation).
                // On relit depuis le fichier d'origine pour garantir l'exactitude.
                if (ts != appliedTrimStart_[static_cast<std::size_t>(i)]
                    || te != appliedTrimEnd_[static_cast<std::size_t>(i)])
                {
                    if (!newPath.empty())
                        loadSampleIntoSlot(i, newPath);
                    appliedTrimStart_[static_cast<std::size_t>(i)] = ts;
                    appliedTrimEnd_  [static_cast<std::size_t>(i)] = te;
                }
            }
        }
        else
        {
            // Nouveau fichier chargé : trim intégré dans loadSampleIntoSlot / cache.
            appliedTrimStart_[static_cast<std::size_t>(i)] = sc.slots[sidx].trimStart;
            appliedTrimEnd_  [static_cast<std::size_t>(i)] = sc.slots[sidx].trimEnd;
        }

        // ── Alignement SlotPlayer V2 sur la scène (fichier + trim) ─────────────
        // importSampleAsync enregistre slotPath_* immédiatement, donc les appels
        // suivants avec la même (fichier, trim) sont des no-ops. Un fichier
        // nouveau pour cette scène (ou un trim différent de celui chargé) relance
        // un import V2 — le SlotPlayer joue le bon PCM.
        if (!newPath.empty())
        {
            const int overrideMode = sc.playModeOverrides[sidx]; // capturé avant le thread
            if (facade_.slotFilePath(i) != newPath
                || facade_.slotTrimStart(i) != sc.slots[sidx].trimStart
                || facade_.slotTrimEnd(i)   != sc.slots[sidx].trimEnd)
            {
                // Nouveau fichier/trim : l'auto-détection fixe le mode. Le callback
                // applique ensuite l'override manuel s'il en existe un.
                // SafePointer : évite le dangling si MainComponent est détruit avant la fin de l'import.
                engine::ImportCallback importCb;
                if (overrideMode >= 0) {
                    juce::Component::SafePointer<MainComponent> safeThis(this);
                    importCb = [safeThis, overrideMode](int s, const engine::AnalysisResult&) {
                        if (auto* mc = safeThis.getComponent())
                            mc->facade_.setSlotMode(s, static_cast<engine::PlayMode>(overrideMode));
                    };
                }
                facade_.importSampleAsync(i, newPath, std::move(importCb),
                                          sc.slots[sidx].trimStart, sc.slots[sidx].trimEnd,
                                          sc.slots[sidx].role, sc.slots[sidx].isRoleManual);
            }
            else if (overrideMode >= 0)
            {
                // Même fichier/trim déjà chargé : pas de réimport, applique l'override directement.
                facade_.setSlotMode(i, static_cast<engine::PlayMode>(overrideMode));
            }
        }
        else
        {
            facade_.clearSlot(i);
        }
    }

    // Second pass: re-apply step states directly from scene data.
    // The setTrackStepCount() calls inside the loop above invoke refreshStepButtons(),
    // which reads seq_.getStep() — still returning old-scene data because the double-
    // buffer has not been flipped yet. This overwrites the setStepState() results for
    // all but the last track. Reading sc.steps[] directly avoids the stale seq_ data.
    for (int i = 0; i < 9; ++i)
    {
        const std::size_t sidx2   = static_cast<std::size_t>(i);
        const int         nSteps2 = sc.trackBarCounts[sidx2] * 16;
        for (int s = 0; s < nSteps2; ++s)
            stepSeqPanel_->setStepState(i, s, sc.steps[sidx2][static_cast<std::size_t>(s)]);
    }

    // Restaurer l'affichage UI du mode de lecture pour les slots avec override.
    // Guard sur slot vide : ne pas afficher un mode coché pour un slot sans sample.
    for (int i = 0; i < 9; ++i)
    {
        const std::size_t sidx3 = static_cast<std::size_t>(i);
        const int ov = sc.playModeOverrides[sidx3];
        if (ov >= 0 && !sc.slots[sidx3].filePath.empty())
            stepSeqPanel_->setSlotMode(i, ov);
    }

    // When a bar-quantized transition is armed (navigateScene pre-armed the buffer),
    // skip: the audio thread will flip at step 0. Otherwise (sequencer stopped or
    // direct applyScene call), prepare immediately for an instant flip.
    {
        // ── Instrumentation stopped-nav silence ──────────────────────────────
        const bool skipPrep = facade_.hasPendingTransition();
        uint32_t nextCRC = 0;
        for (int t = 0; t < 9; ++t)
            for (int s = 0; s < engine::kMaxSteps; ++s)
                if (nextStepBuf.steps[t][s]) nextCRC ^= static_cast<uint32_t>(t * 512u + s + 1u);
        juce::Logger::writeToLog("[DIAG] applyScene idx=" + juce::String(idx)
            + " playing=" + juce::String((int)facade_.isPlaying())
            + " skipPrep=" + juce::String((int)skipPrep)
            + " teState=" + juce::String(facade_.transitionStateRaw())
            + " nextStepCRC=0x" + juce::String::toHexString(nextCRC));
        if (!skipPrep)
            facade_.prepareStepBuffer(nextStepBuf);
        else
            juce::Logger::writeToLog("[DIAG] WARNING applyScene: prepareStepBuffer SKIPPED");
        // ─────────────────────────────────────────────────────────────────────
    }

    // Appliquer le gain Serum de la nouvelle scène — petite rampe de 250 ms pour
    // éviter un saut audible (le crossfade de gains des slots sampler est géré
    // par le moteur V2 via TransitionEngine/GainRamps ; le bus Serum lui n'est
    // pas rampe côté moteur, on garde ici une mini-rampe UI sur serumUserGain_).
    const float serumGainTarget = sc.serumGain > 0.f ? sc.serumGain : serumGainBefore;
    if (facade_.isPlaying())
    {
        serumUserGain_.store(serumGainBefore, std::memory_order_relaxed);
        serumGainRamp_ = { true, serumGainBefore, serumGainTarget, 0, 250 };
        // PR2 §6.2 : morph UI dub seulement si les niveaux résolus diffèrent.
        // Si égaux : les valeurs sont déjà bonnes (ou le morph moteur les applique) —
        // évite un morph fantôme de 4 s quand les scènes héritent le même dub.
        const int resolvedFrom = (fromIdx >= 0) ? fromIdx : idx;
        const auto lvlFrom = sceneStore_.resolveSceneLevel(resolvedFrom);
        const auto lvlTo   = sceneStore_.resolveSceneLevel(idx);
        const bool dubChanged = (lvlFrom.feedback != lvlTo.feedback)
                             || (lvlFrom.wet      != lvlTo.wet)
                             || (lvlFrom.tone     != lvlTo.tone)
                             || (lvlFrom.drive    != lvlTo.drive);
        if (dubChanged)
            facade_.startDubDelayMorph(resolvedFrom, idx, 4000.f);
    }
    else
    {
        serumUserGain_.store(serumGainTarget, std::memory_order_relaxed);
    }

    // Restore Serum preset for this scene
    restoreSerumState(sc.serumState);
    currentPresetName_ = juce::String::fromUTF8(sc.serumPresetName.c_str());
    if (currentPresetName_.isNotEmpty())
        serumHost_.setPresetNameManual(currentPresetName_);
    else
        serumHost_.clearManualPresetName();
    if (!serumZone_.isEmpty()) repaint(serumZone_);

    prefetchNeighborScenes(idx);
}


// ═══ refreshSceneEditorFromDefinition ════════════════════════════════════════
// Met à jour l'éditeur UI depuis sceneStore_[sceneIndex] uniquement.
// INTERDIT ici : importSampleAsync, stagePcm, setSlotGain moteur,
//               setSlotMode moteur, mutation AudioGraph, mutation SlotPlayer.
// Appelé dans la branche isDirectCommit pour afficher la définition sélectionnée
// indépendamment du RuntimeSlotState (qui joue potentiellement une autre scène).
void MainComponent::refreshSceneEditorFromDefinition(int sceneIndex) noexcept
{
    if (sceneIndex < 0 || sceneIndex >= kMaxScenes) return;
    const auto sc = sceneStore_.resolveScene(sceneIndex);

    stepSeqPanel_->resetViewToStart();

    using MT = engine::mix::MixContentType;
    static constexpr MT kDefaultTypes[9] = {
        MT::LOOP, MT::BASS, MT::KICK, MT::SNARE, MT::HIHAT,
        MT::PAD, MT::SYNTH, MT::PERC, MT::LOOP,
    };

    for (int i = 0; i < 9; ++i)
    {
        const auto sz    = static_cast<std::size_t>(i);
        const auto& sl   = sc.slots[sz];
        const bool loaded = !sl.filePath.empty();

        stepSeqPanel_->setSlotFilePath   (i, sl.filePath);
        stepSeqPanel_->setSlotLoaded     (i, loaded);
        if (!loaded)
            stepSeqPanel_->setSlotWaveform(i, {});
        else if (stepSeqPanel_->getSlotEnvelopeSize(i) == 0)
        {
            // Slot chargé mais enveloppe absente (1ère affichage de cette scène en DIRECT).
            const engine::AssetId wid = engine::assetIdFor(sl.filePath, sl.trimStart, sl.trimEnd);
            juce::Component::SafePointer<MainComponent> safeThis(this);
            waveformCache_.request(i, sl.filePath, sl.trimStart, sl.trimEnd, wid,
                [safeThis](int s, std::vector<float> env) {
                    if (auto* mc = safeThis.getComponent())
                        mc->stepSeqPanel_->setSlotWaveform(s, std::move(env));
                });
        }
        // Slot non vide avec enveloppe : conserver la waveform déjà affichée.
        stepSeqPanel_->setSlotMuted      (i, sl.muted);
        stepSeqPanel_->setSlotVolume     (i, sl.userGain);
        stepSeqPanel_->setSlotGainManual (i, sc.isGainManual[sz]);
        stepSeqPanel_->setSlotPitchOffset(i, sl.semitones);

        const int ov   = sc.playModeOverrides[sz];
        const int mode = (ov >= 0 && loaded) ? ov : static_cast<int>(sl.mode);
        stepSeqPanel_->setSlotMode(i, mode);

        const int nSteps = sc.trackBarCounts[sz] * 16;
        stepSeqPanel_->setTrackStepCount(i, nSteps);
        for (int s = 0; s < nSteps && s < 512; ++s)
            stepSeqPanel_->setStepState(i, s, sc.steps[sz][static_cast<std::size_t>(s)]);

        stepSeqPanel_->setSlotRoleInfoDirect(i, loaded,
            engine::SlotRoleInfo{ sl.role, sl.isRoleManual });

        {
            const auto mt = (loaded && sl.role != engine::SlotRole::Unknown
                             && sl.role != engine::SlotRole::Fx)
                ? engine::roleToMixType(sl.role) : kDefaultTypes[i];
            stepSeqPanel_->setSlotContentType(i, loaded ? engine::mix::contentTypeName(mt) : "",
                                              loaded && sl.isRoleManual);
        }
    }

    prefetchNeighborScenes(sceneIndex);
}

void MainComponent::prefetchNeighborScenes(int sceneIdx) noexcept
{
    for (const int delta : { -1, +1 })
    {
        const int ni = sceneIdx + delta;
        if (ni < 0 || ni >= kMaxScenes) continue;
        // PR2 §7.2 : résolu — sinon on précharge les waveforms de rien (slots hérités bruts vides)
        const auto sc = sceneStore_.resolveScene(ni);
        for (int i = 0; i < 9; ++i)
        {
            const auto& sl = sc.slots[static_cast<std::size_t>(i)];
            if (sl.filePath.empty()) continue;
            const engine::AssetId id = engine::assetIdFor(sl.filePath, sl.trimStart, sl.trimEnd);
            waveformCache_.prefetch(sl.filePath, sl.trimStart, sl.trimEnd, id);
        }
    }
}

bool MainComponent::cancelPendingTransition()
{
    if (facade_.cancelPendingTransition())
    {
        updateSceneLabel();
        juce::Logger::writeToLog("[NAV] transition annulée — retour à Scene "
            + juce::String(facade_.currentSceneIdx() + 1));
        return true;
    }
    juce::Logger::writeToLog("[NAV] annulation refusée (COMMIT déjà engagé ou rien d'armé)");
    return false;
}

void MainComponent::navigateScene(int delta)
{
    const int current = facade_.currentSceneIdx();
    const int pending = facade_.pendingSceneIdx();
    const bool hasPend = facade_.hasPendingTransition();
    const int base    = (pending >= 0 && hasPend) ? pending : current;
    const int target  = juce::jlimit(0, kMaxScenes - 1, base + delta);

    // ── ANNULATION : re-clic sur la cible pendante, ou retour sur la scène courante ──
    if (pending >= 0 && facade_.isPlaying() && (target == current || target == pending))
    {
        cancelPendingTransition();
        return;
    }

    if (target == current) return;

    if (!facade_.isPlaying())
    {
        // Séquenceur arrêté : annuler A→B armé éventuel, puis changement immédiat.
        facade_.clearPendingTransition();
        const int oldIdx = current;
        juce::Logger::writeToLog("[DIAG] nav stopped " + juce::String(oldIdx) + "->" + juce::String(target)
            + " hasPend=" + juce::String((int)facade_.hasPendingTransition())
            + " teState=" + juce::String(facade_.transitionStateRaw()));
        facade_.setCurrentScene(target);
        applyScene(target, oldIdx);
        updateSceneLabel();
        return;
    }

    // ── Fenêtre COMMIT (audio a compilé, timer pas encore appliqué) ──
    // transition_ n'est plus Idle mais plus Armed non plus → prepareDirectPlan échouerait.
    if (pending >= 0 && !facade_.hasPendingTransition())
    {
        juce::Logger::writeToLog("[NAV] COMMIT en cours — navigation ignorée");
        return;
    }

    // ── RE-CIBLAGE : transition armée + nouvelle cible ──
    if (pending >= 0)
    {
        if (!facade_.canPrepareDirectPlan(current, target))
        {
            juce::Logger::writeToLog("[NAV] scene " + juce::String(target + 1)
                + " non préchargeable — transition vers " + juce::String(pending + 1)
                + " maintenue");
            return;
        }
        if (!cancelPendingTransition()) return;
    }

    // Séquenceur en lecture : PREPARE → COMMIT (DIRECT)
    // PR2 : sync COMPLET résolu pour les deux scènes avant prepareDirectPlan.
    // - Courante : syncV2SceneLive (active conservé — état audio live, règle existante)
    // - Cible    : syncV2Scene (active recalculé depuis le résolu)
    // active de la courante n'est JAMAIS recalculé ici — cf. §5 spec PR2.
    syncV2SceneLive(current);
    syncV2Scene(target);

    if (facade_.prepareDirectPlan(current, target)) {
        // Plan armé — le COMMIT audio fera tout au même sample T.
    } else {
        juce::Logger::writeToLog("prepareDirectPlan: scene " + juce::String(target) + " not ready — transition aborted");
        updateSceneLabel();
        return;
    }
    sceneNumLabel_.setText("Scene " + juce::String(current + 1) +
                           " \xe2\x86\x92 " + juce::String(target + 1),  // →
                           juce::dontSendNotification);
    transitionStatusBar_.setSelectedScene(target);
}

void MainComponent::resetCurrentScene()
{
    const int cur = facade_.currentSceneIdx();
    for (int i = 0; i < 9; ++i)
    {
        auto& sc = editableSceneSlot(i);
        const auto si = static_cast<std::size_t>(i);
        sc.steps[si].fill(false);
        sc.slots[si].active = false;   // filePath conservé, steps vides → false
        const int numSteps = facade_.getTrackStepCount(i);
        for (int s = 0; s < numSteps; ++s)
        {
            stepSeqPanel_->setStepState(i, s, false);
            facade_.setStep(i, s, false);
        }
    }
    facade_.flipPatternBuffer();
    syncMirrorFrom(cur);
    // sc.used reste true : barrière sérialisée (§11-Q8)
}

void MainComponent::resetCurrentSceneFull()
{
    const int cur = facade_.currentSceneIdx();
    for (int i = 0; i < 9; ++i)
    {
        auto& sc = editableSceneSlot(i);
        const auto si = static_cast<std::size_t>(i);
        sc.steps[si].fill(false);
        sc.slots[si].filePath.clear();
        sc.slots[si].trimStart = 0;
        sc.slots[si].trimEnd   = 0;
        sc.slots[si].active    = false;
        const int numSteps = facade_.getTrackStepCount(i);
        for (int s = 0; s < numSteps; ++s)
        {
            stepSeqPanel_->setStepState(i, s, false);
            facade_.setStep(i, s, false);
        }
        facade_.clearSlot(i);
        stepSeqPanel_->setSlotFilePath(i, "");
        stepSeqPanel_->setSlotLoaded(i, false);
    }
    facade_.flipPatternBuffer();
    syncMirrorFrom(cur);
}

void MainComponent::copyCurrentSceneToNext()
{
    // Scènes source disponibles : toutes les scènes utilisées sauf la courante
    juce::PopupMenu menu;
    int itemId = 1;
    for (int i = 0; i < kMaxScenes; ++i)
    {
        // PR2 §7.3 : résolu — sinon une scène qui n'hérite que par résolution est absente du menu
        if (i == facade_.currentSceneIdx() || !sceneStore_.resolveScene(i).isUsedDerived())
            { ++itemId; continue; }
        menu.addItem(itemId, "Scene " + juce::String(i + 1));
        ++itemId;
    }

    if (menu.getNumItems() == 0)
        return;

    menu.showMenuAsync(
        juce::PopupMenu::Options()
            .withTargetComponent(&sceneCopyBtn_)
            .withPreferredPopupDirection(juce::PopupMenu::Options::PopupDirection::upwards),
        [this](int result)
        {
            if (result <= 0) return;
            const int srcIdx    = result - 1;  // itemId == sceneIndex + 1
            const int dstIdx    = facade_.currentSceneIdx();
            const auto resolved = sceneStore_.resolveScene(srcIdx);
            const auto dubLvl   = sceneStore_.resolveSceneLevel(srcIdx);
            auto& dst           = sceneStore_.getScene(dstIdx);
            // Copier le contenu résolu (9 slots Own)
            for (int i = 0; i < engine::kMaxSlots; ++i)
            {
                const auto si          = static_cast<std::size_t>(i);
                dst.slots[si]          = resolved.slots[si];
                dst.steps[si]          = resolved.steps[si];
                dst.trackBarCounts[si] = resolved.trackBarCounts[si];
                dst.playModeOverrides[si] = resolved.playModeOverrides[si];
                dst.slotOwnership[si]  = true;
            }
            // Dub : résolu (évite « posséder les défauts » d'une scène qui héritait)
            dst.dubDelayFeedback = dubLvl.feedback;
            dst.dubDelayWet      = dubLvl.wet;
            dst.dubDelayTone     = dubLvl.tone;
            dst.dubDelayDrive    = dubLvl.drive;
            dst.sceneOwned       = true;
            dst.used             = true;
            // Serum : par scène, la destination garde le sien
            juce::Logger::writeToLog("Scene " + juce::String(srcIdx + 1) +
                                     " copied into scene " + juce::String(dstIdx + 1));
            applyScene(dstIdx);
        });
}

void MainComponent::applyDubDelayMorph(float t)
{
    // PR2 §6.3 : niveaux résolus — sinon une scène qui hérite interpole depuis
    // les valeurs brutes de son store (vides → départ faux pendant 4 s).
    const auto from = sceneStore_.resolveSceneLevel(facade_.getMorphFromSceneIdx());
    const auto to   = sceneStore_.resolveSceneLevel(facade_.getMorphToSceneIdx());
    auto& delay = facade_.delay();
    const auto lerp  = [](float a, float b, float x) { return a + (b - a) * x; };
    delay.setFeedback(lerp(from.feedback, to.feedback, t));
    delay.setWet     (lerp(from.wet,      to.wet,      t));
    delay.setTone    (lerp(from.tone,     to.tone,     t));
    delay.setDrive   (lerp(from.drive,    to.drive,    t));
}

void MainComponent::onPitchOffsetChanged(int slot, float semitones)
{
    // 1. Persist in current scene (matérialise si Inherit)
    auto& sc = editableSceneSlot(slot);
    sc.slots[static_cast<std::size_t>(slot)].semitones = semitones;

    // 2. Update panel checkmark
    stepSeqPanel_->setSlotPitchOffset(slot, semitones);

    // 3. Instant repitch
    facade_.setSlotTransposeSemitones(slot, semitones);
    syncMirrorFrom(facade_.currentSceneIdx());
}

engine::mix::MixContentType MainComponent::serumContentTypeForMix() const noexcept
{
    switch (serumContentType_.load(std::memory_order_relaxed))
    {
        case engine::analysis::ContentCategory::KICK:  return engine::mix::MixContentType::KICK;
        case engine::analysis::ContentCategory::SNARE: return engine::mix::MixContentType::SNARE;
        case engine::analysis::ContentCategory::HIHAT: return engine::mix::MixContentType::HIHAT;
        case engine::analysis::ContentCategory::BASS:  return engine::mix::MixContentType::BASS;
        case engine::analysis::ContentCategory::SYNTH: return engine::mix::MixContentType::SYNTH;
        case engine::analysis::ContentCategory::PAD:   return engine::mix::MixContentType::PAD;
        case engine::analysis::ContentCategory::PERC:  return engine::mix::MixContentType::PERC;
        default:                                       return engine::mix::MixContentType::OTHER;
    }
}
