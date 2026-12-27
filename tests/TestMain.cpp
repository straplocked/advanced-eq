/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pfs_test/Presets.h>
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <juce_gui_basics/juce_gui_basics.h>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const pfs::test::TemporaryPresetFolder presets;

    juce::UnitTestRunner runner;
    runner.setAssertOnFailure (false);

    // Arguments: parts of the names of the tests to run
    if (argc > 1)
    {
        juce::Array<juce::UnitTest*> chosen;
        for (auto* test : juce::UnitTest::getTestsInCategory ("AdvancedEQ"))
            for (int i = 1; i < argc; ++i)
                if (test->getName().containsIgnoreCase (argv[i]))
                    chosen.addIfNotAlreadyThere (test);
        runner.runTests (chosen);
    }
    else
        runner.runTestsInCategory ("AdvancedEQ");

    int failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
        if (auto* r = runner.getResult (i))
            failures += r->failures;

    std::printf ("\n%s: %d failure(s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures);
    return failures == 0 ? 0 : 1;
}
