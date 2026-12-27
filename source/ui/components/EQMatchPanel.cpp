/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "EQMatchPanel.h"
#include "../LookAndFeel/ColourPalette.h"

namespace
{
    constexpr int kRowHeight = 24, kGap = 6, kLabelWidth = 72;
}

EQMatchPanel::EQMatchPanel (AdvancedEQProcessor& p, pfs::ClashMonitor& m)
    : processor (p), match (p.getEqMatch()), monitor (m)
{
    const auto setUp = [this] (juce::TextButton& button, const char* id, std::function<void()> onClick)
    {
        button.setComponentID (id);
        button.setColour (juce::TextButton::buttonOnColourId, ColourPalette::compositeCurve().withAlpha (0.3f));
        button.onClick = [this, onClick = std::move (onClick)] { onClick(); refresh(); };
        addAndMakeVisible (button);
    };
    setUp (listenButton,  "match.listen",  [this] { match.setListening (! match.isListening()); });
    setUp (restartButton, "match.restart", [this] { match.restart(); });
    setUp (sourceButton,  "match.source",  [this] { showSourceMenu(); });
    setUp (recordButton,  "match.record",  [this] { match.setRecording (! match.isRecording()); });
    setUp (saveButton,    "match.save",    [this] { saveReference(); });
    setUp (matchButton,   "match.go",      [this] { match.match(); });
    setUp (backButton,    "match.back",    [this] { match.goBack(); });
    setUp (finishButton,  "match.finish",  [this] { match.finish(); });
    setUp (closeButton,   "match.close",   [this] { if (onClose) onClose(); });
    closeButton.setColour (juce::TextButton::buttonColourId, juce::Colours::transparentBlack);
    closeButton.setColour (juce::TextButton::textColourOffId, ColourPalette::textDim());
    recordButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff4d4d).withAlpha (0.45f));

    detailSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    detailSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, kRowHeight - 4);
    detailSlider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + (v < 1.5 ? " band" : " bands"); };
    detailSlider.setComponentID ("match.detail");
    detailSlider.onValueChange = [this] { match.setNumBands (juce::roundToInt (detailSlider.getValue())); };
    addAndMakeVisible (detailSlider);

    for (auto* label : { &ownState, &referenceState, &hint })
    {
        label->setFont (pfs::Fonts::getBody (12.0f));
        label->setColour (juce::Label::textColourId, ColourPalette::textDim());
        label->setMinimumHorizontalScale (0.8f);
        label->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (label);
    }
    refresh();
}

EQMatchPanel::~EQMatchPanel()
{
    match.setOpen (false);
}

void EQMatchPanel::visibilityChanged()
{
    match.setOpen (isVisible());
    if (isVisible())
    {
        lastTickMs = juce::Time::getMillisecondCounter();
        startTimerHz (15);
        refresh();
    }
    else
        stopTimer();
}

void EQMatchPanel::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (ColourPalette::panelTop().withAlpha (0.97f));
    g.fillRoundedRectangle (bounds, 6.0f);
    g.setColour (dropHighlight ? ColourPalette::compositeCurve() : ColourPalette::knobEdge().brighter (0.3f));
    g.drawRoundedRectangle (bounds.reduced (0.5f), 6.0f, dropHighlight ? 2.0f : 1.0f);

    auto area = getLocalBounds().reduced (10, 6);
    g.setFont (pfs::Fonts::getBold (13.0f));
    g.setColour (ColourPalette::textBright());
    g.drawText ("EQ Match", area.removeFromTop (kRowHeight), juce::Justification::centredLeft, false);
    g.setFont (pfs::Fonts::getBody (12.0f));
    for (const char* name : { "This track", "Reference" })
    {
        g.drawText (name, area.removeFromTop (kRowHeight).withWidth (kLabelWidth), juce::Justification::centredLeft, false);
        area.removeFromTop (kGap);
    }
}

void EQMatchPanel::resized()
{
    auto area = getLocalBounds().reduced (10, 6);
    closeButton.setBounds (area.removeFromTop (kRowHeight).removeFromRight (22).withHeight (20));

    auto row = area.removeFromTop (kRowHeight).withTrimmedLeft (kLabelWidth);
    listenButton.setBounds (row.removeFromLeft (150).reduced (0, 1));
    restartButton.setBounds (row.removeFromRight (74).reduced (0, 1));
    ownState.setBounds (row.reduced (4, 0));
    area.removeFromTop (kGap);

    row = area.removeFromTop (kRowHeight).withTrimmedLeft (kLabelWidth);
    sourceButton.setBounds (row.removeFromLeft (150).reduced (0, 1));
    saveButton.setBounds (row.removeFromRight (44).reduced (0, 1));
    row.removeFromRight (4);
    recordButton.setBounds (row.removeFromRight (56).reduced (0, 1));
    referenceState.setBounds ((recordButton.isVisible() ? row : row.withRight (recordButton.getRight())).reduced (4, 0));
    area.removeFromTop (kGap);

    hint.setBounds (area.removeFromTop (18).expanded (4, 0));
    area.removeFromTop (kGap - 2);

    row = area.removeFromTop (kRowHeight);
    matchButton.setBounds (row);
    finishButton.setBounds (row.removeFromRight (70));
    row.removeFromRight (4);
    backButton.setBounds (row.removeFromRight (60));
    detailSlider.setBounds (row.withTrimmedRight (4));
}

//==============================================================================
const pfs::ClashMonitor::Track* EQMatchPanel::findChosenTrack() const
{
    if (match.getSource() != EqMatch::Source::otherTrack)
        return nullptr;
    if (const auto* track = monitor.findTrack (chosenTrackId); track != nullptr && ! track->isSelf)
        return track;
    for (const auto& track : monitor.getTracks())       // it was removed and came back
        if (! track.isSelf && track.name == chosenTrack)
            return &track;
    return nullptr;
}

void EQMatchPanel::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounter();
    const double seconds = juce::jmin (0.5, (now - lastTickMs) * 0.001);
    lastTickMs = now;

    const auto* track = findChosenTrack();
    const double before = match.getOwn().getSeconds();
    match.update (seconds, track != nullptr ? &track->levelsDb : nullptr);
    ownSilentFor = match.isListening() && match.getOwn().getSeconds() <= before ? ownSilentFor + seconds : 0.0;
    refresh();
}

juce::String EQMatchPanel::describe (const SpectrumAverager& average, bool active) const
{
    const int seconds = (int) average.getSeconds();
    if (seconds == 0)
        return active ? "Waiting for sound" : "Nothing yet";
    return juce::String (seconds) + (active ? " s and counting" : " s heard");
}

juce::String EQMatchPanel::getHint() const
{
    using Source = EqMatch::Source;
    if (match.isMatched())
        return "Move the slider for a coarser or finer match.";
    if (match.getError().isNotEmpty())
        return match.getError() + ". Choose another reference.";
    if (match.isLoading())
        return "Reading the file...";
    if (match.getSource() == Source::none)
        return "Choose what this track should sound like, or drop an audio file here.";
    if (match.isRecording())
        return "Play the part you like, then press Record again.";
    if (match.getSource() == Source::sidechain && match.getReference().getSeconds() <= 0.0)
        return "Route the reference to this plugin's sidechain and play it.";
    if (match.getReference().getSeconds() < EqMatch::kMinSeconds)
        return match.getSource() == Source::thisTrack ? "Press Record and play the part you like." : "Play the reference.";
    if (! match.isListening() && match.getOwn().getSeconds() < EqMatch::kMinSeconds)
        return "Press Listen and play the part that should change.";
    if (match.isListening() && ownSilentFor > 1.5)
        return "No sound on this track. Play the part that should change.";
    if (! match.isReady())
        return "Listening...";
    if (match.getMaxBands() == 0)
        return "All 24 bands are in use. Remove some first.";
    return match.getOwn().getSeconds() < 15.0 ? "The white line settles as it hears more." : "Ready. The white line shows the difference.";
}

void EQMatchPanel::refresh()
{
    const bool matched = match.isMatched();
    const auto source = match.getSource();
    const bool recordable = source == EqMatch::Source::thisTrack;

    listenButton.setToggleState (match.isListening(), juce::dontSendNotification);
    listenButton.setButtonText (match.isListening() ? "Listening" : "Listen");
    ownState.setText (describe (match.getOwn(), match.isListening() && ! matched), juce::dontSendNotification);

    sourceButton.setButtonText (source == EqMatch::Source::none ? "Choose..." : match.getSourceName());
    recordButton.setToggleState (match.isRecording(), juce::dontSendNotification);
    if (recordButton.isVisible() != recordable)
    {
        recordButton.setVisible (recordable);
        resized();
    }
    const bool live = source == EqMatch::Source::sidechain || match.isRecording() || (source == EqMatch::Source::otherTrack && findChosenTrack() != nullptr);
    juce::String state;
    if (source == EqMatch::Source::stored)
        state = match.isLoading() ? "Reading..." : match.getError().isEmpty() ? "Ready" : juce::String();
    else if (source != EqMatch::Source::none)
        state = describe (match.getReference(), live && ! matched);
    referenceState.setText (state, juce::dontSendNotification);
    hint.setText (getHint(), juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &listenButton, &restartButton, &sourceButton, &recordButton })
        c->setEnabled (! matched);
    saveButton.setEnabled (match.getReference().getSeconds() >= EqMatch::kMinSeconds);

    matchButton.setVisible (! matched);
    matchButton.setEnabled (match.isReady() && match.getMaxBands() > 0);
    for (auto* c : std::initializer_list<juce::Component*> { &backButton, &finishButton, &detailSlider })
        c->setVisible (matched);
    if (matched && ! detailSlider.isMouseButtonDown())
    {
        const int most = juce::jmax (2, match.getMaxBands());
        if ((int) detailSlider.getMaximum() != most)
            detailSlider.setRange (1.0, most, 1.0);
        detailSlider.setValue (match.getNumBands(), juce::dontSendNotification);
    }
}

//==============================================================================
void EQMatchPanel::showSourceMenu()
{
    using Source = EqMatch::Source;
    const auto choose = [this] (Source source, const juce::String& name)
    {
        return [safe = SafePointer<EQMatchPanel> (this), source, name]
        {
            if (safe != nullptr)
            {
                safe->match.setSource (source, name);
                safe->refresh();
            }
        };
    };

    const auto source = match.getSource();
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getLookAndFeel());
    menu.addItem ("Another part of this track", true, source == Source::thisTrack, choose (Source::thisTrack, "This track"));
    menu.addItem ("Sidechain input", true, source == Source::sidechain, choose (Source::sidechain, "Sidechain"));

    menu.addSectionHeader ("Other tracks with an Advanced plugin");
    bool any = false;
    for (const auto& track : monitor.getTracks())
    {
        if (track.isSelf)
            continue;
        any = true;
        const bool chosen = source == Source::otherTrack && track.id == chosenTrackId;
        menu.addItem (track.name, true, chosen, [safe = SafePointer<EQMatchPanel> (this), id = track.id, name = track.name]
        {
            if (safe == nullptr)
                return;
            safe->chosenTrackId = id;
            safe->chosenTrack = name;
            safe->match.setSource (Source::otherTrack, name);
            safe->refresh();
        });
    }
    if (! any)
        menu.addItem ("None right now", false, false, nullptr);

    menu.addSectionHeader ("Files");
    menu.addItem ("Open an audio file...", [safe = SafePointer<EQMatchPanel> (this)] { if (safe != nullptr) safe->chooseFile(); });
    auto saved = EqMatch::getReferenceFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + EqMatch::kReferenceExtension);
    saved.sort();
    for (const auto& file : saved)
        menu.addItem (file.getFileNameWithoutExtension(), [safe = SafePointer<EQMatchPanel> (this), file]
        {
            if (safe != nullptr)
            {
                safe->match.loadFile (file);
                safe->refresh();
            }
        });

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (sourceButton).withDeletionCheck (*this));
}

void EQMatchPanel::chooseFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Open a reference", juce::File::getSpecialLocation (juce::File::userMusicDirectory),
                                                   juce::String ("*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*") + EqMatch::kReferenceExtension);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = SafePointer<EQMatchPanel> (this)] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File())
                return;
            safe->match.loadFile (fc.getResult());
            safe->refresh();
        });
}

void EQMatchPanel::saveReference()
{
    const auto folder = EqMatch::getReferenceFolder();
    folder.createDirectory();
    const auto name = juce::File::createLegalFileName (juce::File::createFileWithoutCheckingPath (match.getSourceName()).getFileNameWithoutExtension());
    chooser = std::make_unique<juce::FileChooser> ("Save the reference", folder.getChildFile (name + EqMatch::kReferenceExtension),
                                                   juce::String ("*") + EqMatch::kReferenceExtension);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
        [safe = SafePointer<EQMatchPanel> (this)] (const juce::FileChooser& fc)
        {
            if (safe == nullptr || fc.getResult() == juce::File())
                return;
            const auto file = fc.getResult().withFileExtension (EqMatch::kReferenceExtension);
            safe->hint.setText (safe->match.saveReference (file) ? "Saved." : file.getFileName() + " could not be written.", juce::dontSendNotification);
        });
}

//==============================================================================
bool EQMatchPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    const juce::File file (files[0]);
    return ! match.isMatched() && files.size() == 1 && (EqMatch::isAudioFile (file) || file.hasFileExtension (EqMatch::kReferenceExtension));
}

void EQMatchPanel::filesDropped (const juce::StringArray& files, int, int)
{
    setDropHighlight (false);
    match.loadFile (juce::File (files[0]));
    refresh();
}
