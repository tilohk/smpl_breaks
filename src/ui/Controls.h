#pragma once

// The building blocks of the editor: knobs with a name, segmented switches for choice
// parameters, the slot on/off square, icon buttons and the output meters.

#include "ui/Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <functional>

namespace ui
{
using APVTS = juce::AudioProcessorValueTreeState;

// Rotary knob: name above (none if empty), value below. Double-click returns to the default.
class Knob : public juce::Component
{
public:
    // fromDefault: the value arc shows how far the knob is from its neutral (default)
    // setting instead of starting at the left end, so a knob that does nothing shows no
    // arc (Decay Off, Bits 16, Pitch 0...). dark: black knob cap (the output knob).
    Knob (APVTS& state, const char* paramId, const juce::String& name, bool fromDefault = false, bool dark = false)
    {
        label.setText (name, juce::dontSendNotification);
        label.setFont (font (12.0f));
        label.setJustificationType (juce::Justification::centred);
        label.setInterceptsMouseClicks (false, false);
        if (name.isNotEmpty())
            addAndMakeVisible (label);

        slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 14);
        slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        slider.getProperties().set ("dark", dark);
        addAndMakeVisible (slider);
        attachment = std::make_unique<APVTS::SliderAttachment> (state, paramId, slider);
        if (auto* p = state.getParameter (paramId))
        {
            if (fromDefault)
                slider.getProperties().set ("origin", p->getDefaultValue());
            slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
            slider.setTooltip (p->getName (64));
        }
    }

    void resized() override
    {
        auto r = getLocalBounds();
        if (label.isVisible())
            label.setBounds (r.removeFromTop (16));
        slider.setBounds (r);
    }

    juce::Slider slider;

private:
    juce::Label label;
    std::unique_ptr<APVTS::SliderAttachment> attachment;
};

// A row of segments for a choice parameter (Mode, Order, Drive Type, Filter Type).
class Segments : public juce::Component
{
public:
    Segments (APVTS& state, const char* paramId, juce::StringArray labelsIn)
        : labels (std::move (labelsIn))
    {
        auto* p = state.getParameter (paramId);
        jassert (p != nullptr);
        attachment = std::make_unique<juce::ParameterAttachment> (*p, [this] (float v) {
            selected = juce::roundToInt (v);
            repaint();
        });
        attachment->sendInitialUpdate();
        setRepaintsOnMouseActivity (true);
    }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced (0.5f);
        const float corner = isVertical() ? 8.0f : bounds.getHeight() / 2.0f;
        g.setColour (colours::background);
        g.fillRoundedRectangle (bounds, corner);

        const int n = labels.size();
        const bool vertical = isVertical();
        const float w = (vertical ? bounds.getHeight() : bounds.getWidth()) / static_cast<float> (n);
        const auto mouse = getMouseXYRelative();
        for (int i = 0; i < n; ++i)
        {
            auto seg = vertical ? bounds.withY (bounds.getY() + w * static_cast<float> (i)).withHeight (w)
                                : bounds.withX (bounds.getX() + w * static_cast<float> (i)).withWidth (w);
            const bool on = i == selected;
            // the selection follows the outline's corners, inset by its margin
            const float selCorner = vertical ? corner - 1.5f : seg.getHeight() / 2.0f - 1.5f;
            if (on)
            {
                g.setColour (colours::accent);
                g.fillRoundedRectangle (seg.reduced (1.5f), selCorner);
            }
            else if (isMouseOver() && seg.contains (mouse.toFloat()))
            {
                g.setColour (colours::surface);
                g.fillRoundedRectangle (seg.reduced (1.5f), selCorner);
            }
            g.setColour (on ? juce::Colours::white : colours::text);
            g.setFont (font (12.0f));
            g.drawFittedText (labels[i], seg.toNearestInt().reduced (3, 0), juce::Justification::centred, 1);
        }
        g.setColour (colours::border.darker (0.15f));
        g.drawRoundedRectangle (bounds, corner, 1.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        const int n = labels.size();
        const int i = isVertical() ? juce::jlimit (0, n - 1, e.y * n / juce::jmax (1, getHeight()))
                                   : juce::jlimit (0, n - 1, e.x * n / juce::jmax (1, getWidth()));
        if (i != selected)
            attachment->setValueAsCompleteGesture (static_cast<float> (i));
    }

private:
    // taller than wide: segments stack top to bottom
    bool isVertical() const { return getHeight() > getWidth(); }

    juce::StringArray labels;
    int selected = 0;
    std::unique_ptr<juce::ParameterAttachment> attachment;
};

// Pill toggle for a bool parameter (Half-time).
class Toggle : public juce::ToggleButton
{
public:
    Toggle (APVTS& state, const char* paramId, const juce::String& text) : juce::ToggleButton (text)
    {
        attachment = std::make_unique<APVTS::ButtonAttachment> (state, paramId, *this);
    }

private:
    std::unique_ptr<APVTS::ButtonAttachment> attachment;
};

// The slot on/off square: filled when the slot is in the chain.
class SlotSquare : public juce::ToggleButton
{
public:
    SlotSquare (APVTS& state, const char* paramId)
    {
        attachment = std::make_unique<APVTS::ButtonAttachment> (state, paramId, *this);
        setTooltip ("Slot in the chain");
    }

    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        const auto r = getLocalBounds().toFloat().reduced (2.0f);
        const float side = juce::jmin (r.getWidth(), r.getHeight());
        const auto sq = juce::Rectangle<float> (side, side).withCentre (r.getCentre());
        // outline always; when on, a filled square inside it with a margin
        if (over && ! getToggleState())
        {
            g.setColour (colours::accent.withAlpha (0.15f));
            g.fillRect (sq);
        }
        g.setColour (colours::accent);
        g.drawRect (sq.reduced (1.0f), 2.0f);
        if (getToggleState())
            g.fillRect (sq.reduced (side * 0.22f));
    }

private:
    std::unique_ptr<APVTS::ButtonAttachment> attachment;
};

// Small icon buttons drawn in code.
class IconButton : public juce::Button
{
public:
    enum class Icon { dice, rescan, userLock };

    IconButton (Icon i, const juce::String& tip) : juce::Button (tip), icon (i) { setTooltip (tip); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto r = getLocalBounds().toFloat().reduced (3.0f);
        const float side = juce::jmin (r.getWidth(), r.getHeight());
        r = juce::Rectangle<float> (side, side).withCentre (r.getCentre());
        // a toggle that is on: accent tile, light ink (like the on state of the pill toggles)
        const bool on = getClickingTogglesState() && getToggleState();
        auto ink = down ? colours::accent.darker (0.2f) : (over ? colours::accent : colours::text);
        auto paper = colours::background;
        if (on)
        {
            paper = down ? colours::accent.darker (0.2f) : (over ? colours::accent.brighter (0.15f) : colours::accent);
            g.setColour (paper);
            g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 5.0f);
            ink = colours::surface;
        }
        g.setColour (ink);
        if (icon == Icon::userLock)
        {
            // a person (head and shoulders) with a small padlock at the bottom right
            const float stroke = juce::jmax (1.4f, side * 0.07f);
            const juce::PathStrokeType pen (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            const float px = r.getX() + side * 0.40f;
            const float headR = side * 0.15f;
            g.drawEllipse (juce::Rectangle<float> (2.0f * headR, 2.0f * headR).withCentre ({ px, r.getY() + side * 0.30f }), stroke);
            juce::Path shoulders;
            shoulders.addCentredArc (px, r.getY() + side * 0.88f, side * 0.29f, side * 0.30f, 0.0f,
                                     -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
            g.strokePath (shoulders, pen);

            const auto body = juce::Rectangle<float> (side * 0.34f, side * 0.26f)
                                  .withPosition (r.getX() + side * 0.62f, r.getY() + side * 0.70f);
            const float shackleR = side * 0.10f;
            const float shackleTop = body.getY() - side * 0.13f;
            g.setColour (paper); // cut the lock out of the shoulder line
            g.fillRoundedRectangle (body.expanded (stroke * 1.2f).withTop (shackleTop - stroke * 1.2f), 3.0f);
            g.setColour (ink);
            g.fillRoundedRectangle (body, side * 0.05f);
            juce::Path shackle;
            shackle.startNewSubPath (body.getCentreX() - shackleR, body.getY());
            shackle.lineTo (body.getCentreX() - shackleR, shackleTop + shackleR);
            shackle.addCentredArc (body.getCentreX(), shackleTop + shackleR, shackleR, shackleR, 0.0f,
                                   -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi);
            shackle.lineTo (body.getCentreX() + shackleR, body.getY());
            g.strokePath (shackle, pen);
        }
        else if (icon == Icon::dice)
        {
            g.drawRoundedRectangle (r.reduced (1.0f), side * 0.18f, 1.6f);
            const float d = side * 0.13f;
            const auto in = r.reduced (side * 0.27f);
            for (auto p : { in.getTopLeft(), in.getTopRight(), in.getCentre(), in.getBottomLeft(), in.getBottomRight() })
                g.drawEllipse (juce::Rectangle<float> (d, d).withCentre (p), 1.2f);
        }
        else
        {
            // "refresh": an open circle running clockwise with a chevron at its end
            const auto c = r.getCentre();
            const float rad = side * 0.34f, stroke = juce::jmax (1.5f, side * 0.08f);
            const float a0 = 0.35f, a1 = juce::MathConstants<float>::twoPi - 0.75f;
            juce::Path arc;
            arc.addCentredArc (c.x, c.y, rad, rad, 0.0f, a0, a1, true);
            const juce::PathStrokeType pen (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
            g.strokePath (arc, pen);
            const auto tip = c.getPointOnCircumference (rad, a1);
            const juce::Point<float> dir (std::cos (a1), std::sin (a1)); // direction of travel at the end
            const float h = side * 0.22f;
            juce::Path head;
            for (float turn : { 0.6f, -0.6f })
            {
                const auto back = juce::Point<float> (-dir.x * std::cos (turn) + dir.y * std::sin (turn),
                                                      -dir.x * std::sin (turn) - dir.y * std::cos (turn));
                head.startNewSubPath (tip);
                head.lineTo (tip + back * h);
            }
            g.strokePath (head, pen);
        }
    }

private:
    Icon icon;
};

// Two vertical peak meters (no scale) with a hold line and a limiter light.
class Meter : public juce::Component
{
public:
    void push (float left, float right, float limiterGain)
    {
        auto follow = [] (float& level, float& hold, int& holdAge, float peak) {
            level = juce::jmax (peak, level * 0.80f); // ~ -20 dB per 300 ms at 30 Hz
            if (peak >= hold)
            {
                hold = peak;
                holdAge = 0;
            }
            else if (++holdAge > 30)
                hold *= 0.9f;
        };
        follow (levels[0], holds[0], holdAges[0], left);
        follow (levels[1], holds[1], holdAges[1], right);
        limiting = limiterGain < 0.995f ? 12 : juce::jmax (0, limiting - 1);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto light = r.removeFromBottom (18.0f);
        r.removeFromBottom (8.0f);

        // two slim bars, centred
        const float barW = 14.0f, gap = 8.0f;
        r = r.withSizeKeepingCentre (2.0f * barW + gap, r.getHeight());
        for (int c = 0; c < 2; ++c)
        {
            const auto bar = r.withX (r.getX() + static_cast<float> (c) * (barW + gap)).withWidth (barW);
            g.setColour (colours::surface);
            g.fillRect (bar);
            const float top = yFor (toDb (levels[c]), bar);
            const float sixDb = yFor (-6.0f, bar);
            g.setColour (colours::meterInk);
            g.fillRect (bar.withTop (juce::jmax (top, sixDb)));
            if (top < sixDb)
            {
                g.setColour (colours::accent);
                g.fillRect (bar.withTop (top).withBottom (sixDb));
            }
            if (holds[c] > 0.0005f)
            {
                g.setColour (holds[c] >= 0.89f ? colours::accent : colours::text);
                g.fillRect (bar.withY (yFor (toDb (holds[c]), bar) - 1.0f).withHeight (2.0f));
            }
            g.setColour (colours::border);
            g.drawRect (bar, 1.0f);
        }

        // limiter light, centred under the bars
        g.setFont (font (11.0f));
        const float textW = 28.0f, dotD = 9.0f;
        const float x0 = light.getCentreX() - (dotD + 6.0f + textW) / 2.0f;
        g.setColour (limiting > 0 ? colours::accent : colours::border);
        g.fillEllipse (x0, light.getCentreY() - dotD / 2.0f, dotD, dotD);
        g.setColour (colours::textSecondary);
        g.drawText ("limit", juce::Rectangle<float> (x0 + dotD + 6.0f, light.getY(), textW, light.getHeight()), juce::Justification::centredLeft);
    }

private:
    static float toDb (float v) { return v > 1e-6f ? 20.0f * std::log10 (v) : -100.0f; }
    static float yFor (float db, juce::Rectangle<float> r)
    {
        // 0 dB a little below the top; -48 dB at the bottom
        const float t = juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 51.0f);
        return r.getBottom() - t * r.getHeight();
    }

    float levels[2] {}, holds[2] {};
    int holdAges[2] {};
    int limiting = 0;
};
} // namespace ui
