/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "AllEqsPanel.h"
#include "GraphGestures.h"
#include "../LookAndFeel/ColourPalette.h"
#include "../../utils/FrequencyUtils.h"
#include "../../utils/MathUtils.h"

namespace
{
    constexpr int kHeaderHeight = 34, kGap = 8, kTitleHeight = 22;
    constexpr int kMaxColumns = 5;

    juce::String dbText (float db) { return pfs::ValueText::fixed (db, 1) + " dB"; }

    GraphGestures::Mods toMods (const juce::ModifierKeys& m)
    {
        return { m.isShiftDown(), m.isAltDown(), m.isCommandDown() };
    }
}

//==============================================================================
/** One EQ. Shows its published settings, and its own idea of them for as long
 *  as the user moves something, because the answer takes a moment. */
class AllEqsPanel::Card : public juce::Component
{
public:
    Card (AllEqsPanel& p, uint64_t instance) : owner (p), id (instance)
    {
        bypassButton.setClickingTogglesState (false);
        bypassButton.setComponentID ("allEqs.bypass");
        bypassButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff4d4d).withAlpha (0.35f));
        bypassButton.onClick = [this]
        {
            owner.session.setBypass (id, state.bypassed == 0);
            owner.session.endGesture (id);
        };
        addAndMakeVisible (bypassButton);

        pinButton.setComponentID ("allEqs.pin");
        pinButton.setColour (juce::TextButton::buttonOnColourId, ColourPalette::compositeCurve().withAlpha (0.3f));
        pinButton.onClick = [this]
        {
            auto& pinned = owner.processor.overview.pinned;
            if (pinned.erase (id) == 0)
                pinned.insert (id);
            owner.refresh();
        };
        addAndMakeVisible (pinButton);

        menuButton.setComponentID ("allEqs.menu");
        menuButton.onClick = [this] { showEqMenu(); };
        addAndMakeVisible (menuButton);

        output.setSliderStyle (juce::Slider::LinearBar);
        output.setRange (-30.0, 30.0, 0.1);
        output.setDoubleClickReturnValue (true, 0.0);
        output.textFromValueFunction = [] (double v) { return dbText ((float) v); };
        output.setComponentID ("allEqs.output");
        output.setColour (juce::Slider::trackColourId, ColourPalette::knobEdge());
        output.setColour (juce::Slider::textBoxTextColourId, ColourPalette::textDim());
        output.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        output.onValueChange = [this]
        {
            owner.session.setOutputGain (id, (float) output.getValue());
            if (! output.isMouseButtonDown())
                owner.session.endGesture (id);
        };
        output.onDragEnd = [this] { owner.session.endGesture (id); };
        addAndMakeVisible (output);
    }

    ~Card() override
    {
        if (isMoving())
            owner.session.endGesture (id);
    }

    struct Clash { float lowHz, highHz, score; juce::String with; };

    void update (const EqLink::State& published, const pfs::ClashMonitor::Track* track, const juce::String& newName,
                 bool own, bool isPinned, std::vector<Clash> newClashes)
    {
        const auto now = juce::Time::getMillisecondCounter();
        const bool changed = std::memcmp (&published.bands, &state.bands, sizeof (state.bands)) != 0
                          || std::memcmp (&published.dynamicGainDb, &state.dynamicGainDb, sizeof (state.dynamicGainDb)) != 0
                          || ! juce::exactlyEqual (published.gainScale, state.gainScale)
                          || ! juce::exactlyEqual (published.proportionalQ, state.proportionalQ);
        if (! isMoving() && now > ownUntil)
        {
            state = published;
            if (changed)
                updateCurve();
            if (! output.isMouseButtonDown())
                output.setValue (state.outputGainDb, juce::dontSendNotification);
            bypassButton.setToggleState (state.bypassed != 0, juce::dontSendNotification);
        }

        name = newName;
        isOwn = own;
        colour = track != nullptr ? track->colour : juce::Colour();
        if (track != nullptr)
            levels = track->displayDb;
        else
            levels.fill (pfs::link::kFloorDb);
        clashes = std::move (newClashes);
        pinButton.setToggleState (isPinned, juce::dontSendNotification);
        repaint();
    }

    uint64_t getId() const { return id; }
    const juce::String& getEqName() const { return name; }

    /** Says for a moment what was just done to this EQ. */
    void flash (const juce::String& text)
    {
        flashText = text;
        flashUntil = juce::Time::getMillisecondCounter() + 1800;
        repaint();
    }

    void resized() override
    {
        auto top = getLocalBounds().removeFromTop (kTitleHeight).reduced (3, 2);
        bypassButton.setBounds (top.removeFromRight (32));
        top.removeFromRight (3);
        output.setVisible (getWidth() > 230);
        if (output.isVisible())
        {
            output.setBounds (top.removeFromRight (56));
            top.removeFromRight (3);
        }
        pinButton.setBounds (top.removeFromRight (28));
        menuButton.setVisible (getWidth() > 170);       // the right click has the same items
        if (menuButton.isVisible())
        {
            top.removeFromRight (3);
            menuButton.setBounds (top.removeFromRight (20));
        }
        titleArea = top.withTrimmedLeft (5);
        graph = getLocalBounds().withTrimmedTop (kTitleHeight).toFloat().reduced (1.0f);
        updateCurve();
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        g.setColour (ColourPalette::curveArea());
        g.fillRoundedRectangle (bounds, 4.0f);

        {
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (graph.toNearestInt());
            paintGraph (g);
        }

        if (! colour.isTransparent())
        {
            g.setColour (colour);
            g.fillRoundedRectangle (titleArea.toFloat().removeFromLeft (4.0f).reduced (0.0f, 2.0f), 2.0f);
        }
        g.setColour (isOwn ? ColourPalette::compositeCurve() : ColourPalette::textBright());
        g.setFont (pfs::Fonts::getBold (12.0f));
        auto title = titleArea.withTrimmedLeft (9);
        const juce::String mark = isOwn ? " (this one)" : "";
        const int markWidth = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), mark)));
        const int nameWidth = juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), name)));
        g.drawText (name, title.removeFromLeft (juce::jmin (nameWidth, title.getWidth() - markWidth)), juce::Justification::centredLeft, true);
        g.drawText (mark, title, juce::Justification::centredLeft, false);

        g.setColour (isOwn ? ColourPalette::compositeCurve().withAlpha (0.6f) : ColourPalette::gridLineStrong());
        g.drawRoundedRectangle (bounds, 4.0f, 1.0f);
    }

    //==========================================================================
    void mouseMove (const juce::MouseEvent& e) override { setHover (findBand (e.position), e.position); }
    void mouseExit (const juce::MouseEvent&) override   { setHover (-1, { -1.0f, -1.0f }); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int band = findBand (e.position);
        if (e.mods.isPopupMenu())
        {
            showMenu (band, e.position);
            return;
        }
        if (band < 0 || e.getNumberOfClicks() > 1)
            return;

        if (GraphGestures::dotClickFor (toMods (e.mods)) == GraphGestures::DotClick::ToggleBypass)
        {
            change (band, ParamIDs::kBypass, state.isOn (band, ParamIDs::kBypass) ? 0.0f : 1.0f);
            finish();
            return;
        }
        moving = band;
        start = { state.get (band, ParamIDs::kFrequency), state.get (band, ParamIDs::kGain), state.get (band, ParamIDs::kQ) };
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (moving < 0)
            return;
        using namespace GraphGestures;
        const auto mods = toMods (e.mods);
        const auto offset = e.position - e.mouseDownPosition;
        change (moving, ParamIDs::kFrequency, dragFrequency (start.hz, offset.x, graph.getWidth(), Constants::kMinFrequency,
                                                             Constants::kMaxFrequency, fineScale (mods)));
        if (dragTargetFor (mods) == DragTarget::FrequencyQ)
            change (moving, ParamIDs::kQ, dragQ (start.q, offset.y, Constants::kMinQ, Constants::kMaxQ, fineScale (mods)));
        else if (shapeHasGain (state.getType (moving)))
            change (moving, ParamIDs::kGain, dragGain (start.gain, offset.y, graph.getHeight() / (2.0f * rangeDb) * scaleOfGain(),
                                                       Constants::kMinGain, Constants::kMaxGain, fineScale (mods)));
        setHover (moving, e.position);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (moving < 0)
            return;
        moving = -1;
        finish();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        if (! graph.contains (e.position))
            return;
        if (const int band = findBand (e.position); band >= 0)
        {
            change (band, ParamIDs::kGain, 0.0f);
            finish();
            return;
        }
        add (e.position, static_cast<FilterType> (GraphGestures::shapeForCreationAt ((e.position.x - graph.getX()) / graph.getWidth())));
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const int band = findBand (e.position);
        if (band < 0)
        {
            // Anywhere else the wheel scrolls the list
            juce::Component::mouseWheelMove (e, wheel);
            return;
        }

        using namespace GraphGestures;
        const auto mods = toMods (e.mods);
        const auto type = state.getType (band);
        const float delta = wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
        switch (wheelTargetFor (mods, type == FilterType::HighPass || type == FilterType::LowPass))
        {
            case WheelTarget::Slope:
                if (const int steps = consumeSlopeSteps (slopeWheel, delta); steps != 0)
                    change (band, ParamIDs::kSlope, (float) Slope::step (type, state.get (band, ParamIDs::kSlope), steps > 0 ? 1 : -1));
                break;
            case WheelTarget::Gain:
            case WheelTarget::GainAndRange:
                change (band, ParamIDs::kGain, wheelDb (state.get (band, ParamIDs::kGain), delta, Constants::kMinGain, Constants::kMaxGain, fineScale (mods)));
                break;
            case WheelTarget::DynamicRange:
                change (band, ParamIDs::kDynRange, wheelDb (state.get (band, ParamIDs::kDynRange), delta, Constants::kMinRange, Constants::kMaxRange, fineScale (mods)));
                break;
            case WheelTarget::Q:
                change (band, ParamIDs::kQ, wheelQ (state.get (band, ParamIDs::kQ), delta, Constants::kMinQ, Constants::kMaxQ, fineScale (mods)));
                break;
        }
        finish();
    }

private:
    static constexpr int kNumPoints = 160;

    bool isMoving() const { return moving >= 0; }
    float scaleOfGain() const { return juce::jmax (0.05f, state.gainScale); }

    float xOf (float hz) const { return graph.getX() + MathUtils::frequencyToNormalized (juce::jmax (1.0f, hz)) * graph.getWidth(); }
    float yOf (float db) const { return graph.getCentreY() - db / rangeDb * 0.5f * graph.getHeight(); }

    juce::Point<float> dotOf (int band) const
    {
        const float gain = GraphGestures::shapeHasGain (state.getType (band)) ? state.get (band, ParamIDs::kGain) * state.gainScale : 0.0f;
        return { xOf (state.get (band, ParamIDs::kFrequency)), yOf (gain) };
    }

    int findBand (juce::Point<float> position) const
    {
        int best = -1;
        float distance = 11.0f;
        for (int b = 0; b < Constants::kMaxBands; ++b)
            if (state.isUsed (b))
                if (const float d = dotOf (b).getDistanceFrom (position); d < distance)
                {
                    distance = d;
                    best = b;
                }
        return best;
    }

    void setHover (int band, juce::Point<float> position)
    {
        hovered = band;
        mouse = position;
        repaint();
    }

    void change (int band, const char* suffix, float value)
    {
        auto& shown = state.bands[(size_t) band][(size_t) EqLink::indexOf (suffix)];
        if (juce::exactlyEqual (shown, value) || ! owner.session.setValue (id, band, suffix, value))
            return;
        shown = value;
        hold();
        updateCurve();
        repaint();
    }

    void finish()
    {
        owner.session.endGesture (id);
        hold();
    }

    /** Until the other EQ has carried out an edit, what it publishes is old. */
    void hold() { ownUntil = juce::Time::getMillisecondCounter() + 150; }

    void add (juce::Point<float> position, FilterType type)
    {
        const float hz = MathUtils::normalizedToFrequency (juce::jlimit (0.0f, 1.0f, (position.x - graph.getX()) / graph.getWidth()));
        const float db = (graph.getCentreY() - position.y) / (0.5f * graph.getHeight()) * rangeDb / scaleOfGain();
        if (owner.session.addBand (id, hz, GraphGestures::shapeHasGain (type) ? db : 0.0f, type) >= 0)
            owner.session.endGesture (id);
    }

    void showMenu (int band, juce::Point<float> position)
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        if (band >= 0)
        {
            const auto item = [&] (juce::PopupMenu& to, const juce::String& text, bool ticked, const char* suffix, float value)
            {
                to.addItem (text, true, ticked, [this, band, suffix, value] { change (band, suffix, value); finish(); });
            };
            const bool bypassed = state.isOn (band, ParamIDs::kBypass);
            item (menu, "Bypass", bypassed, ParamIDs::kBypass, bypassed ? 0.0f : 1.0f);
            item (menu, "Delete", false, ParamIDs::kActive, 0.0f);
            menu.addSeparator();

            juce::PopupMenu shapes, slopes, stereo;
            const auto types = ParamIDs::getFilterTypeNames();
            for (int i = 0; i < types.size(); ++i)
                item (shapes, types[i], (int) state.getType (band) == i, ParamIDs::kType, (float) i);
            for (double slope : Slope::kSteps)
                if (std::abs (Slope::clampFor (state.getType (band), slope) - slope) < 0.01)
                    item (slopes, ParamIDs::slopeToText (slope), std::abs (state.get (band, ParamIDs::kSlope) - slope) < 0.01, ParamIDs::kSlope, (float) slope);
            const auto placements = ParamIDs::getStereoPlacementNames();
            for (int i = 0; i < placements.size(); ++i)
                item (stereo, placements[i], (int) state.get (band, ParamIDs::kStereo) == i, ParamIDs::kStereo, (float) i);
            menu.addSubMenu ("Shape", shapes);
            menu.addSubMenu ("Slope", slopes);
            menu.addSubMenu ("Stereo", stereo);
            item (menu, "Invert Gain", false, ParamIDs::kGain, -state.get (band, ParamIDs::kGain));
        }
        else
        {
            menu.addItem ("Add Band Here", graph.contains (position) && state.findFree() >= 0, false, [this, position] { add (position, FilterType::Bell); });
        }
        menu.addSeparator();
        addEqItems (menu);
        menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this));
    }

    void showEqMenu()
    {
        juce::PopupMenu menu;
        menu.setLookAndFeel (&getLookAndFeel());
        addEqItems (menu);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menuButton).withDeletionCheck (*this));
    }

    void addEqItems (juce::PopupMenu& menu)
    {
        juce::PopupMenu presets;
        owner.addPresetItems (presets, id);
        menu.addItem ("Copy EQ", [this] { owner.copyEq (id); });
        menu.addItem ("Paste EQ", ! owner.processor.getPresetManager().fromClipboardText (juce::SystemClipboard::getTextFromClipboard()).empty(), false, [this] { owner.pasteEq (id); });
        menu.addSubMenu ("Load Preset", presets);
        menu.addItem ("Reset EQ", [this] { if (owner.session.loadPreset (id, {}, true)) flash ("Reset"); });
        menu.addSeparator();
        menu.addItem ("Undo in This EQ", [this] { owner.session.undo (id); });
        menu.addItem ("Redo in This EQ", [this] { owner.session.redo (id); });
    }

    void updateCurve()
    {
        if (graph.isEmpty())
            return;

        std::array<double, kNumPoints> sum {};
        float largest = 0.0f;
        for (int b = 0; b < Constants::kMaxBands; ++b)
        {
            if (! state.isUsed (b))
                continue;
            const auto type = state.getType (b);
            const float still = state.get (b, ParamIDs::kGain) * state.gainScale;
            if (GraphGestures::shapeHasGain (type))
                largest = juce::jmax (largest, std::abs (still));
            if (state.isOn (b, ParamIDs::kBypass))
                continue;
            const bool dynamic = state.isOn (b, ParamIDs::kDynEnabled) && ! state.isOn (b, ParamIDs::kSpectralOn);
            const float gain = juce::jlimit (-60.0f, 60.0f, still + (dynamic ? state.dynamicGainDb[(size_t) b] : 0.0f));
            const float q = state.get (b, ParamIDs::kQ);
            filter.prepare (juce::jmax (8000.0f, state.sampleRate));
            filter.setParameters (type, state.get (b, ParamIDs::kFrequency), type == FilterType::Bell ? EqBand::tightenQ (q, gain, state.proportionalQ) : q,
                                  gain, state.get (b, ParamIDs::kSlope));
            for (int i = 0; i < kNumPoints; ++i)
                sum[(size_t) i] += filter.getMagnitudeAtFrequency (MathUtils::normalizedToFrequency ((float) i / (float) (kNumPoints - 1)));
        }

        // Large enough for every dot, but never while one is being dragged
        if (! isMoving())
            rangeDb = largest > 14.5f ? 32.0f : 16.0f;

        curve.clear();
        for (int i = 0; i < kNumPoints; ++i)
        {
            const juce::Point<float> p { graph.getX() + graph.getWidth() * (float) i / (float) (kNumPoints - 1),
                                         yOf (juce::jlimit (-2.0f * rangeDb, 2.0f * rangeDb, (float) sum[(size_t) i])) };
            if (i == 0)
                curve.startNewSubPath (p);
            else
                curve.lineTo (p);
        }
    }

    void paintGraph (juce::Graphics& g)
    {
        g.setColour (ColourPalette::gridLineStrong());
        for (float hz : { 100.0f, 1000.0f, 10000.0f })
            g.fillRect (xOf (hz), graph.getY(), 1.0f, graph.getHeight());

        // Spectrum, -90 to 0 dB
        juce::Path spectrum;
        spectrum.startNewSubPath (xOf (pfs::link::kMinHz), graph.getBottom() + 1.0f);
        for (int i = 0; i < pfs::link::kNumBands; ++i)
            spectrum.lineTo (xOf (pfs::link::bandToHz ((float) i)),
                             juce::jmap (juce::jlimit (-95.0f, 0.0f, levels[(size_t) i]), -90.0f, 0.0f, graph.getBottom(), graph.getY()));
        spectrum.lineTo (xOf (pfs::link::kMaxHz), graph.getBottom() + 1.0f);
        spectrum.closeSubPath();
        g.setColour ((colour.isTransparent() ? ColourPalette::textDim() : colour).withAlpha (state.bypassed != 0 ? 0.12f : 0.25f));
        g.fillPath (spectrum);

        const Clash* underMouse = nullptr;
        for (const auto& c : clashes)
        {
            const auto area = juce::Rectangle<float>::leftTopRightBottom (xOf (c.lowHz), graph.getY(), xOf (c.highHz), graph.getBottom());
            const auto red = juce::Colour (0xffff4d4d);
            g.setColour (red.withAlpha (0.03f + 0.09f * juce::jlimit (0.0f, 1.0f, c.score)));
            g.fillRect (area);
            g.setColour (red);
            g.fillRect (area.withTop (area.getBottom() - 3.0f));
            if (hovered < 0 && underMouse == nullptr && area.contains (mouse))
                underMouse = &c;
        }

        g.setColour (ColourPalette::axisText().withAlpha (0.5f));
        g.fillRect (graph.getX(), yOf (0.0f), graph.getWidth(), 1.0f);

        g.setColour (ColourPalette::compositeCurve().withAlpha (state.bypassed != 0 ? 0.3f : 1.0f));
        g.strokePath (curve, juce::PathStrokeType (1.6f));

        for (int b = 0; b < Constants::kMaxBands; ++b)
        {
            if (! state.isUsed (b))
                continue;
            const auto dot = juce::Rectangle<float> (b == hovered || b == moving ? 12.0f : 8.0f, 0.0f);
            const auto circle = dot.withHeight (dot.getWidth()).withCentre (dotOf (b));
            g.setColour (ColourPalette::bandColour (b));
            if (state.isOn (b, ParamIDs::kBypass))
                g.drawEllipse (circle.reduced (0.7f), 1.4f);
            else
                g.fillEllipse (circle);
        }

        juce::String note;
        if (juce::Time::getMillisecondCounter() < flashUntil)
        {
            note = flashText;
        }
        else if (hovered >= 0 && state.isUsed (hovered))
        {
            const auto type = state.getType (hovered);
            note = ParamIDs::getFilterTypeNames()[(int) type] + "  " + FrequencyUtils::formatFrequency (state.get (hovered, ParamIDs::kFrequency));
            if (GraphGestures::shapeHasGain (type))
                note << "  " << dbText (state.get (hovered, ParamIDs::kGain));
            note << "  Q " << juce::String (state.get (hovered, ParamIDs::kQ), 2);
        }
        else if (underMouse != nullptr)
        {
            note = "Clashes with " + underMouse->with;
        }
        if (note.isNotEmpty())
        {
            g.setFont (pfs::Fonts::getBody (11.0f));
            auto box = graph.withTop (graph.getBottom() - 21.0f).withTrimmedBottom (4.0f).reduced (4.0f, 0.0f);
            box.setWidth (juce::jmin (box.getWidth(), juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), note) + 12.0f));
            g.setColour (ColourPalette::background().withAlpha (0.85f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (ColourPalette::textBright());
            g.drawText (note, box, juce::Justification::centred, true);
        }
    }

    AllEqsPanel& owner;
    const uint64_t id;
    EqLink::State state;
    juce::String name;
    juce::Colour colour;
    bool isOwn = false;
    pfs::ClashMonitor::Bands levels {};
    std::vector<Clash> clashes;

    juce::TextButton bypassButton { "Byp" }, pinButton { "Pin" }, menuButton { juce::String::charToString (0x25BE) };
    juce::Slider output;
    juce::Rectangle<int> titleArea;
    juce::Rectangle<float> graph;
    float rangeDb = 16.0f;
    juce::Path curve;
    CascadedFilter filter;

    int moving = -1, hovered = -1;
    struct { float hz = 0.0f, gain = 0.0f, q = 1.0f; } start;
    juce::Point<float> mouse { -1.0f, -1.0f };
    float slopeWheel = 0.0f;
    juce::uint32 ownUntil = 0, flashUntil = 0;
    juce::String flashText;
};

//==============================================================================
AllEqsPanel::AllEqsPanel (AdvancedEQProcessor& p, pfs::ClashMonitor& m) : processor (p), monitor (m)
{
    title.setText ("All EQs", juce::dontSendNotification);
    title.setFont (pfs::Fonts::getBold (14.0f));
    title.setColour (juce::Label::textColourId, ColourPalette::textBright());
    addAndMakeVisible (title);

    filter.setTextToShowWhenEmpty ("Filter by track name", ColourPalette::textDim());
    filter.setFont (pfs::Fonts::getBody (12.0f));
    filter.setColour (juce::TextEditor::backgroundColourId, ColourPalette::knobBackground());
    filter.setColour (juce::TextEditor::textColourId, ColourPalette::textBright());
    filter.setColour (juce::TextEditor::outlineColourId, ColourPalette::gridLineStrong());
    filter.onTextChange = [this] { refresh(); };
    filter.onEscapeKey = [this] { filter.clear(); refresh(); };
    addAndMakeVisible (filter);

    fewer.onClick = [this] { setColumns (processor.overview.columns - 1); };
    more.onClick = [this] { setColumns (processor.overview.columns + 1); };
    closeButton.onClick = [this] { if (onClose) onClose(); };
    for (auto* b : { &fewer, &more, &closeButton })
        addAndMakeVisible (*b);

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    filter.setComponentID ("allEqs.filter");
    fewer.setComponentID ("allEqs.zoom");
    more.setComponentID ("allEqs.zoom");
    closeButton.setComponentID ("allEqs.close");
}

AllEqsPanel::~AllEqsPanel() = default;

void AllEqsPanel::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimerHz (20);
    }
    else
    {
        stopTimer();
        cards.clear();
    }
}

void AllEqsPanel::setColumns (int columns)
{
    processor.overview.columns = juce::jlimit (1, kMaxColumns, columns);
    layOutCards();
    repaint();
}

void AllEqsPanel::mouseMagnify (const juce::MouseEvent&, float scale)
{
    if (scale > 1.05f || scale < 0.95f)
        setColumns (processor.overview.columns + (scale > 1.0f ? -1 : 1));
}

bool AllEqsPanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey || ! onClose)
        return false;
    onClose();
    return true;
}

//==============================================================================
AllEqsPanel::Card* AllEqsPanel::findCardUnderMouse() const
{
    for (const auto& c : cards)
        if (c->isMouseOver (true))
            return c.get();
    return nullptr;
}

void AllEqsPanel::copyEq (uint64_t instance)
{
    session.update();
    const auto settings = session.getSettings (instance);
    if (settings.empty())
        return;
    juce::SystemClipboard::copyTextToClipboard (processor.getPresetManager().toClipboardText (settings));
    if (auto* card = static_cast<Card*> (findCard (instance)))
        card->flash ("Copied");
}

bool AllEqsPanel::pasteEq (uint64_t instance)
{
    const auto settings = processor.getPresetManager().fromClipboardText (juce::SystemClipboard::getTextFromClipboard());
    const bool done = ! settings.empty() && session.applySettings (instance, settings);
    if (auto* card = static_cast<Card*> (findCard (instance)))
        card->flash (done ? "Pasted" : "No EQ on the clipboard");
    return done;
}

bool AllEqsPanel::copyUnderMouse()
{
    const auto* card = findCardUnderMouse();
    if (card != nullptr)
        copyEq (card->getId());
    return card != nullptr;
}

bool AllEqsPanel::pasteUnderMouse()
{
    const auto* card = findCardUnderMouse();
    if (card != nullptr)
        pasteEq (card->getId());
    return card != nullptr;
}

bool AllEqsPanel::undoUnderMouse (bool redo)
{
    const auto* card = findCardUnderMouse();
    if (card != nullptr)
        redo ? session.redo (card->getId()) : session.undo (card->getId());
    return card != nullptr;
}

/** The user's own presets first, then the factory ones, a submenu per category. */
void AllEqsPanel::addPresetItems (juce::PopupMenu& menu, uint64_t instance)
{
    auto& library = processor.getPresetManager();
    library.rescanUserPresets();        // another EQ may have saved one

    juce::PopupMenu group;
    juce::String groupName;
    const auto endGroup = [&]
    {
        if (group.containsAnyActiveItems())
            menu.addSubMenu (groupName, group);
        group = {};
    };
    for (const int index : library.getDisplayOrder())
    {
        const auto& preset = library.getAllPresets()[(size_t) index];
        const auto wanted = preset.isFactory ? preset.category
                          : preset.category == "User" ? juce::String ("My Presets") : "My Presets: " + preset.category;
        if (wanted != groupName)
        {
            endGroup();
            groupName = wanted;
        }
        group.addItem (preset.name, [this, instance, name = preset.name, isFactory = preset.isFactory]
        {
            if (session.loadPreset (instance, name, isFactory))
                if (auto* card = static_cast<Card*> (findCard (instance)))
                    card->flash (name);
        });
    }
    endGroup();
}

void AllEqsPanel::refresh()
{
    session.update();
    monitor.update();

    // Name every EQ after its track, and number those that share one
    struct Entry { const EqLink::Session::Instance* eq; const pfs::ClashMonitor::Track* track; juce::String name; bool pinned; };
    std::vector<Entry> entries;
    std::map<pfs::ClashMonitor::TrackId, std::vector<uint64_t>> perTrack;
    for (const auto& eq : session.getInstances())
        if (const auto* track = monitor.getTrackOf (eq.id))
            perTrack[track->id].push_back (eq.id);
    for (auto& [track, ids] : perTrack)
        std::sort (ids.begin(), ids.end(), [this] (uint64_t a, uint64_t b)
        {
            const bool aLast = monitor.isLastInChain (a), bLast = monitor.isLastInChain (b);
            return aLast != bLast ? bLast : a < b;
        });

    const auto ownId = processor.getTrackLink().getId();
    const auto wanted = filter.getText().trim();
    for (const auto& eq : session.getInstances())
    {
        const auto* track = monitor.getTrackOf (eq.id);
        Entry e { &eq, track, track != nullptr ? track->name : juce::String ("EQ"), processor.overview.pinned.count (eq.id) != 0 };
        if (track != nullptr)
            if (const auto& ids = perTrack[track->id]; ids.size() > 1)
                e.name << " #" << (int) (std::find (ids.begin(), ids.end(), eq.id) - ids.begin()) + 1;
        if (wanted.isEmpty() || e.name.containsIgnoreCase (wanted))
            entries.push_back (std::move (e));
    }
    std::sort (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b)
    {
        if (a.pinned != b.pinned)
            return a.pinned;
        const int order = a.name.compareNatural (b.name);
        return order != 0 ? order < 0 : a.eq->id < b.eq->id;
    });

    // Keep the cards of the EQs that are still there
    bool moved = entries.size() != cards.size();
    std::vector<std::unique_ptr<Card>> next;
    for (size_t i = 0; i < entries.size(); ++i)
    {
        auto it = std::find_if (cards.begin(), cards.end(), [&] (const auto& c) { return c != nullptr && c->getId() == entries[i].eq->id; });
        moved = moved || (size_t) (it - cards.begin()) != i;
        if (it != cards.end())
        {
            next.push_back (std::move (*it));
        }
        else
        {
            next.push_back (std::make_unique<Card> (*this, entries[i].eq->id));
            content.addAndMakeVisible (*next.back());
        }

        std::vector<Card::Clash> clashes;
        if (const auto* track = entries[i].track)
            for (const auto& c : monitor.getClashes())
                if (c.trackA == track->id || c.trackB == track->id)
                    if (const auto* other = monitor.findTrack (c.trackA == track->id ? c.trackB : c.trackA))
                        clashes.push_back ({ c.lowHz, c.highHz, c.score, other->name });
        next.back()->update (entries[i].eq->state, entries[i].track, entries[i].name, entries[i].eq->id == ownId,
                             entries[i].pinned, std::move (clashes));
    }
    cards = std::move (next);

    const auto newMessage = ! cards.empty() ? juce::String()
                          : wanted.isNotEmpty() ? "No track matches \"" + wanted + "\"" : juce::String ("Looking for EQs...");
    if (std::exchange (message, newMessage) != newMessage)
        repaint();
    if (moved)
        layOutCards();
}

void AllEqsPanel::layOutCards()
{
    // Fill the panel if the shape stays reasonable, scroll otherwise
    const int columns = juce::jmax (1, juce::jmin (processor.overview.columns, juce::jmax (1, (int) cards.size())));
    const int width = viewport.getWidth() - viewport.getScrollBarThickness();
    const int cardWidth = juce::jmax (120, (width - (columns - 1) * kGap) / columns);
    const int rows = ((int) cards.size() + columns - 1) / columns;
    const int height = viewport.getHeight();
    const int cardHeight = juce::jlimit (juce::jmin (90, height), juce::jmax (90, height),
                                         juce::jlimit (cardWidth / 2, juce::jmax (cardWidth / 2, rows <= 1 ? height : cardWidth * 4 / 5), (height - (rows - 1) * kGap) / juce::jmax (1, rows)));

    content.setSize (juce::jmax (1, width), juce::jmax (1, rows * (cardHeight + kGap) - kGap));
    for (size_t i = 0; i < cards.size(); ++i)
        cards[i]->setBounds ((int) i % columns * (cardWidth + kGap), (int) i / columns * (cardHeight + kGap), cardWidth, cardHeight);
}

void AllEqsPanel::paint (juce::Graphics& g)
{
    g.fillAll (ColourPalette::background());
    if (message.isNotEmpty())
    {
        g.setColour (ColourPalette::textDim());
        g.setFont (pfs::Fonts::getBody (13.0f));
        g.drawText (message, viewport.getBounds(), juce::Justification::centred, true);
    }
}

void AllEqsPanel::resized()
{
    auto bounds = getLocalBounds().reduced (kGap, 0);
    auto header = bounds.removeFromTop (kHeaderHeight).reduced (0, 6);
    title.setBounds (header.removeFromLeft (70));
    closeButton.setBounds (header.removeFromRight (24));
    header.removeFromRight (12);
    more.setBounds (header.removeFromRight (24));
    header.removeFromRight (3);
    fewer.setBounds (header.removeFromRight (24));
    header.removeFromRight (12);
    filter.setBounds (header.removeFromLeft (juce::jmin (220, header.getWidth())));
    viewport.setBounds (bounds.withTrimmedBottom (kGap));
    layOutCards();
}

juce::Component* AllEqsPanel::findCard (uint64_t instance) const
{
    for (const auto& c : cards)
        if (c->getId() == instance)
            return c.get();
    return nullptr;
}

int AllEqsPanel::getNumVisibleCards() const { return (int) cards.size(); }
