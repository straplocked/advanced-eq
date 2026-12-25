/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Seeing and editing the EQs of other tracks from one window.
 */

#include "PluginProcessor.h"
#include "ui/components/AllEqsPanel.h"
#include "TestHelpers.h"

#if JUCE_MAC
 #include <CoreFoundation/CFRunLoop.h>
#else
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }
#endif

class EqLinkTests : public juce::UnitTest
{
public:
    EqLinkTests() : juce::UnitTest ("All EQs", "AdvancedEQ") {}

    void runTest() override
    {
        AdvancedEQProcessor vocal, bass;
        for (auto [p, name] : { std::pair (&vocal, "Lead Vocal"), std::pair (&bass, "Bass") })
        {
            juce::AudioProcessor::TrackProperties properties;
            properties.name = name;
            p->updateTrackProperties (properties);
            p->prepareToPlay (48000.0, 512);
        }
        const auto vocalId = vocal.getTrackLink().getId(), bassId = bass.getTrackLink().getId();
        bass.getBandEditor().add (80.0f, 4.0f);
        const auto get = [&] (AdvancedEQProcessor& p, int band, const char* suffix) { return p.getBandEditor().get (band, suffix); };

        EqLink::Session session;

        beginTest ("Every EQ shows up with its settings");
        expect (waitFor ([&]
        {
            session.update();
            const auto* b = session.find (bassId);
            return session.find (vocalId) != nullptr && b != nullptr && b->state.isUsed (0);
        }));
        if (const auto* b = session.find (bassId))
        {
            expectWithinAbsoluteError (b->state.get (0, ParamIDs::kFrequency), 80.0f, 0.1f);
            expectWithinAbsoluteError (b->state.get (0, ParamIDs::kGain), 4.0f, 0.05f);
            expect (b->state.findFree() == 1);
        }

        beginTest ("An edit arrives as one gesture and one undo step");
        {
            struct Host : juce::AudioProcessorListener
            {
                int begun = 0, ended = 0;
                void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
                void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
                void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++begun; }
                void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { ++ended; }
            } host;
            bass.addListener (&host);
            for (int i = 1; i <= 10; ++i)
            {
                session.setValue (bassId, 0, ParamIDs::kFrequency, 80.0f + 4.0f * (float) i);
                session.setValue (bassId, 0, ParamIDs::kGain, 4.0f - 0.7f * (float) i);
                pump (10);
            }
            session.endGesture (bassId);
            expect (waitFor ([&] { return host.ended == 2; }));
            expectEquals (host.begun, 2);
            expectWithinAbsoluteError (get (bass, 0, ParamIDs::kFrequency), 120.0f, 0.2f);
            expectWithinAbsoluteError (get (bass, 0, ParamIDs::kGain), -3.0f, 0.05f);
            bass.removeListener (&host);

            session.undo (bassId);
            expect (waitFor ([&] { return std::abs (get (bass, 0, ParamIDs::kFrequency) - 80.0f) < 0.2f; }),
                    "undo: " + juce::String (get (bass, 0, ParamIDs::kFrequency)));
            expectWithinAbsoluteError (get (bass, 0, ParamIDs::kGain), 4.0f, 0.05f);
        }

        beginTest ("Adding a band clears what was left in it; other EQs stay as they are");
        {
            bass.getBandEditor().set (1, ParamIDs::kDynEnabled, 1.0f);
            session.update();
            expectEquals (session.addBand (bassId, 500.0f, -6.0f, FilterType::HighShelf), 1);
            session.endGesture (bassId);
            expect (waitFor ([&] { return bass.getBandEditor().isUsed (1); }));
            expectEquals (get (bass, 1, ParamIDs::kDynEnabled), 0.0f);
            expect (bass.getBandEditor().getType (1) == FilterType::HighShelf);
            expectWithinAbsoluteError (get (bass, 1, ParamIDs::kGain), -6.0f, 0.05f);
            for (int b = 0; b < Constants::kMaxBands; ++b)
                expect (! vocal.getBandEditor().isUsed (b));
        }

        beginTest ("Bypass and output gain");
        session.setBypass (bassId, true);
        session.setOutputGain (bassId, -4.0f);
        session.endGesture (bassId);
        expect (waitFor ([&] { session.update(); const auto* b = session.find (bassId); return b != nullptr && b->state.bypassed != 0; }));
        expectWithinAbsoluteError (bass.getAPVTS().getRawParameterValue (ParamIDs::kOutputGain)->load(), -4.0f, 0.05f);

        beginTest ("The panel lists them by name, filters, and drags a band");
        {
            pfs::ClashMonitor monitor (vocal.getTrackLink());
            AllEqsPanel panel (vocal, monitor);
            panel.setSize (800, 400);
            panel.setVisible (false);
            panel.setVisible (true);
            juce::Component* card = nullptr;
            expect (waitFor ([&] { card = panel.findCard (bassId); return panel.getNumVisibleCards() == 2 && panel.findCard (vocalId) != nullptr; }));
            if (card != nullptr)
            {
                expect (card->getX() < panel.findCard (vocalId)->getX(), "Bass before Lead Vocal");
                juce::Image image (juce::Image::ARGB, card->getWidth(), card->getHeight(), true);
                juce::Graphics g (image);
                card->paintEntireComponent (g, true);

                const float x = 1.0f + std::log (get (bass, 0, ParamIDs::kFrequency) / 10.0f) / std::log (3000.0f) * (float) (card->getWidth() - 2);
                const float graphHeight = (float) card->getHeight() - 24.0f;
                const float y = 23.0f + 0.5f * graphHeight * (1.0f - get (bass, 0, ParamIDs::kGain) / 16.0f);
                const juce::Point<float> from { x, y }, to { x + 60.0f, y + 40.0f };
                card->mouseDown (event (*card, from, from));
                card->mouseDrag (event (*card, to, from));
                card->mouseUp (event (*card, to, from));
                expect (waitFor ([&] { return get (bass, 0, ParamIDs::kGain) < 2.0f && get (bass, 0, ParamIDs::kFrequency) > 100.0f; }),
                        juce::String (get (bass, 0, ParamIDs::kFrequency)) + " Hz, " + juce::String (get (bass, 0, ParamIDs::kGain)) + " dB");
            }

            for (auto* child : panel.getChildren())
                if (auto* editor = dynamic_cast<juce::TextEditor*> (child))
                    editor->setText ("voc");
            expect (waitFor ([&] { return panel.getNumVisibleCards() == 1; }));
            expect (panel.findCard (vocalId) != nullptr);
        }

        beginTest ("An EQ that is removed disappears");
        {
            auto extra = std::make_unique<AdvancedEQProcessor>();
            const auto id = extra->getTrackLink().getId();
            expect (waitFor ([&] { session.update(); return session.find (id) != nullptr; }));
            extra.reset();
            session.update();
            expect (session.find (id) == nullptr);
            expect (! session.setBypass (id, true));
        }
    }

private:
    static juce::MouseEvent event (juce::Component& c, juce::Point<float> at, juce::Point<float> down)
    {
        const auto now = juce::Time::getCurrentTime();
        return { juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                 &c, &c, now, down, now, 1, at != down };
    }

    static void pump (int ms)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (juce::Time::getMillisecondCounter() < end)
        {
           #if JUCE_MAC
            CFRunLoopRunInMode (kCFRunLoopDefaultMode, 0.002, true);
           #else
            if (! juce::detail::dispatchNextMessageOnSystemQueue (true))
                juce::Thread::sleep (1);
           #endif
        }
    }

    static bool waitFor (const std::function<bool()>& condition)
    {
        for (int i = 0; i < 300; ++i)
        {
            if (condition())
                return true;
            pump (10);
        }
        return false;
    }
};

static EqLinkTests eqLinkTests;
