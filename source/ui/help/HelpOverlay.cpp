/*
 * Advanced EQ - Open-source parametric equalizer plugin
 * Copyright (C) 2024-2026 Advanced EQ contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "HelpOverlay.h"
#include <pfs_core/pfs_core.h>

HelpOverlay::HelpOverlay()
{
    setInterceptsMouseClicks (false, false);
    startTimerHz (15);
}

void HelpOverlay::timerCallback()
{
    auto* parent = getParentComponent();
    if (parent == nullptr)
        return;

    auto mouseScreenPos = juce::Desktop::getMousePosition();
    auto localPos = getLocalPoint (nullptr, mouseScreenPos);

    if (! getLocalBounds().contains (localPos))
    {
        if (lastHoveredID.isNotEmpty() || showingTooltip)
        {
            lastHoveredID = {};
            currentHelpText = {};
            hoverTicks = 0;
            showingTooltip = false;
            repaint();
        }
        return;
    }

    // Walk the parent's component tree (not ourselves)
    auto parentPos = parent->getLocalPoint (nullptr, mouseScreenPos);
    auto* hoveredComp = findDeepestComponentWithID (parent, parentPos);

    juce::String hoveredID;
    if (hoveredComp != nullptr)
        hoveredID = hoveredComp->getComponentID();

    if (hoveredID != lastHoveredID)
    {
        // Mouse moved to a different component — reset delay
        lastHoveredID = hoveredID;
        hoverTicks = 0;
        if (showingTooltip)
        {
            showingTooltip = false;
            currentHelpText = {};
            repaint();
        }
        return;
    }

    if (hoveredID.isNotEmpty() && ! showingTooltip)
    {
        ++hoverTicks;
        if (hoverTicks >= kHoverDelayTicks)
        {
            currentHelpText = HelpText::getHelpText (hoveredID);
            if (currentHelpText.isNotEmpty() && hoveredComp != nullptr)
            {
                currentTargetBounds = getLocalArea (hoveredComp, hoveredComp->getLocalBounds());
                showingTooltip = true;
                repaint();
            }
        }
    }
}

void HelpOverlay::paint (juce::Graphics& g)
{
    if (! showingTooltip || currentHelpText.isEmpty())
        return;

    drawHelpTooltip (g, currentHelpText, currentTargetBounds);
}

void HelpOverlay::drawHelpTooltip (juce::Graphics& g, const juce::String& text,
                                    juce::Rectangle<int> targetBounds)
{
    const float maxWidth = 280.0f;
    const float padding = 8.0f;
    const float vertPadding = 5.0f;

    g.setFont (pfs::Fonts::getBody (12.0f));

    // Measure text with wrapping
    juce::AttributedString attrText;
    attrText.append (text, pfs::Fonts::getBody (12.0f), ColourPalette::textBright());
    attrText.setJustification (juce::Justification::centredLeft);

    juce::TextLayout layout;
    layout.createLayout (attrText, maxWidth);

    float textWidth = juce::jmin (layout.getWidth() + padding * 2.0f, maxWidth + padding * 2.0f);
    float textHeight = layout.getHeight() + vertPadding * 2.0f;

    // Position: above the component, centered horizontally
    float x = targetBounds.getCentreX() - textWidth / 2.0f;
    float y = targetBounds.getY() - textHeight - 6.0f;

    // If tooltip would go above the top, show it below
    if (y < 0.0f)
        y = (float) targetBounds.getBottom() + 6.0f;

    // Clamp horizontal
    x = juce::jlimit (4.0f, (float) getWidth() - textWidth - 4.0f, x);

    auto tooltipBounds = juce::Rectangle<float> (x, y, textWidth, textHeight);

    // Frosted glass background (matching EqCurveDisplay::drawTooltip style)
    juce::ColourGradient tooltipGrad (
        ColourPalette::controlBar().withAlpha (0.92f), 0, tooltipBounds.getY(),
        ColourPalette::panelBottom().withAlpha (0.88f), 0, tooltipBounds.getBottom(), false);
    g.setGradientFill (tooltipGrad);
    g.fillRoundedRectangle (tooltipBounds, 4.0f);

    // 3D bevel border edges
    g.setColour (ColourPalette::bevelLight());
    g.drawLine (tooltipBounds.getX() + 4.0f, tooltipBounds.getY(),
                tooltipBounds.getRight() - 4.0f, tooltipBounds.getY(), 0.5f);
    g.drawLine (tooltipBounds.getX(), tooltipBounds.getY() + 4.0f,
                tooltipBounds.getX(), tooltipBounds.getBottom() - 4.0f, 0.5f);
    g.setColour (ColourPalette::bevelDark());
    g.drawLine (tooltipBounds.getX() + 4.0f, tooltipBounds.getBottom(),
                tooltipBounds.getRight() - 4.0f, tooltipBounds.getBottom(), 0.5f);
    g.drawLine (tooltipBounds.getRight(), tooltipBounds.getY() + 4.0f,
                tooltipBounds.getRight(), tooltipBounds.getBottom() - 4.0f, 0.5f);

    // Subtle outline
    g.setColour (ColourPalette::gridLine().withAlpha (0.5f));
    g.drawRoundedRectangle (tooltipBounds, 4.0f, 0.5f);

    // Draw wrapped text
    layout.draw (g, tooltipBounds.reduced (padding, vertPadding));
}

juce::Component* HelpOverlay::findDeepestComponentWithID (juce::Component* root,
                                                           juce::Point<int> pos)
{
    if (root == nullptr || root == this)
        return nullptr;

    // Check children in reverse order (topmost first)
    for (int i = root->getNumChildComponents() - 1; i >= 0; --i)
    {
        auto* child = root->getChildComponent (i);
        if (child == this || ! child->isVisible())
            continue;

        // Skip the EQ curve display area entirely
        if (child->getComponentID() == "curve.display")
            continue;

        auto localPos = child->getLocalPoint (root, pos);
        if (child->getLocalBounds().contains (localPos))
        {
            // Recurse to find deepest
            auto* deeper = findDeepestComponentWithID (child, localPos);
            if (deeper != nullptr && deeper->getComponentID().isNotEmpty())
                return deeper;
            if (child->getComponentID().isNotEmpty())
                return child;
        }
    }

    return nullptr;
}
