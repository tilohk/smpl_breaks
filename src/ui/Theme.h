#pragma once

// Colours, fonts and the look-and-feel (arc knobs like audible_spec, in the
// smpl_breaks palette).

#include <juce_gui_basics/juce_gui_basics.h>

namespace ui
{
namespace colours
{
    inline const juce::Colour background { 0xfff2f0ea };
    inline const juce::Colour text { 0xff111111 };
    inline const juce::Colour accent { 0xffff4f1f };
    inline const juce::Colour border { 0xffb9b5aa };
    inline const juce::Colour textSecondary { 0xff6b6862 };
    inline const juce::Colour surface { 0xfffbfaf7 }; // knob caps, waveform paper
    inline const juce::Colour accentTint { 0xfff9c4b2 }; // marks on the waveform
    inline const juce::Colour headerBand { 0xffe7e2d6 }; // slot headers, a warm step below the background
    inline const juce::Colour divider { 0xffcfcabe };    // thin column lines
    inline const juce::Colour meterInk { 0xff403f3d };   // meter bars and the output knob cap
} // namespace colours

inline juce::Font font (float height, bool bold = false)
{
    return juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain);
}

inline juce::Font titleFont (float height)
{
    // Avenir Next ships with macOS; JUCE falls back to the default font if it is missing.
    return juce::FontOptions().withName ("Avenir Next").withStyle ("Demi Bold").withHeight (height);
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        using namespace colours;
        setColourScheme ({ background, background, surface, border, text, accent, text, surface, text });
        setColour (juce::ResizableWindow::backgroundColourId, background);
        setColour (juce::Label::textColourId, text);
        setColour (juce::Slider::textBoxTextColourId, textSecondary);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.3f));
        setColour (juce::TextEditor::backgroundColourId, surface);
        setColour (juce::TextEditor::textColourId, text);
        setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.3f));
        setColour (juce::TextEditor::outlineColourId, border);
        setColour (juce::TextEditor::focusedOutlineColourId, accent);
        setColour (juce::CaretComponent::caretColourId, text);
        setColour (juce::TextButton::buttonColourId, surface);
        setColour (juce::TextButton::buttonOnColourId, accent);
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, juce::Colours::white);
        setColour (juce::ComboBox::backgroundColourId, surface);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::outlineColourId, text.withAlpha (0.55f));
        setColour (juce::ComboBox::arrowColourId, textSecondary);
        setColour (juce::PopupMenu::backgroundColourId, surface);
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::PopupMenu::headerTextColourId, accent);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
        setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour (juce::ToggleButton::textColourId, text);
        setColour (juce::ToggleButton::tickColourId, accent);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                           float start, float end, juce::Slider& slider) override
    {
        const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (2.0f);
        const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) / 2.0f;
        const auto centre = bounds.getCentre();
        const float track = juce::jmax (2.5f, radius * 0.15f);
        const float arcRadius = radius - track / 2.0f;
        const float angle = start + pos * (end - start);
        // knobs with an "origin" (pitch, attack, output...) draw their arc from their 0
        const auto& props = slider.getProperties();
        const float from = props.contains ("origin") ? start + static_cast<float> (props["origin"]) * (end - start) : start;
        const bool dark = props["dark"];

        juce::Path background, value;
        background.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, start, end, true);
        value.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, juce::jmin (from, angle), juce::jmax (from, angle), true);
        const juce::PathStrokeType stroke (track, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        g.setColour (colours::border);
        g.strokePath (background, stroke);
        if (std::abs (angle - from) > 0.001f)
        {
            g.setColour (slider.isEnabled() ? colours::accent : colours::border.darker (0.2f));
            g.strokePath (value, stroke);
        }

        const float inner = arcRadius - track * 1.4f;
        const auto cap = juce::Rectangle<float> (inner * 2.0f, inner * 2.0f).withCentre (centre);
        g.setColour (dark ? colours::meterInk : colours::surface);
        g.fillEllipse (cap);
        g.setColour (dark ? colours::meterInk : colours::border);
        g.drawEllipse (cap, 1.0f);
        const auto tip = centre.getPointOnCircumference (inner * 0.82f, angle);
        g.setColour (dark ? colours::surface : colours::text);
        g.drawLine ({ centre.getPointOnCircumference (inner * 0.2f, angle), tip }, 2.0f);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& colour,
                               bool over, bool down) override
    {
        auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        auto fill = colour;
        if (! button.isEnabled())
            fill = fill.withMultipliedAlpha (0.4f);
        else if (down)
            fill = fill.darker (0.12f);
        else if (over)
            fill = fill.brighter (0.08f);
        // same box as the loop pickers
        const float corner = juce::jmin (6.0f, bounds.getHeight() / 2.0f);
        g.setColour (fill);
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (colours::text.withAlpha (0.55f));
        g.drawRoundedRectangle (bounds, corner, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int height) override
    {
        return font (juce::jmin (14.0f, static_cast<float> (height) * 0.58f));
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool over, bool) override
    {
        // pill: accent when on
        auto bounds = button.getLocalBounds().toFloat().reduced (1.0f);
        const bool on = button.getToggleState();
        const float corner = bounds.getHeight() / 2.0f;
        g.setColour (on ? colours::accent : (over ? colours::surface : colours::background));
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (on ? colours::accent : colours::border.darker (0.15f));
        g.drawRoundedRectangle (bounds, corner, 1.0f);
        g.setColour (on ? juce::Colours::white : colours::text);
        g.setFont (font (12.5f));
        g.drawFittedText (button.getButtonText(), button.getLocalBounds().reduced (6, 0),
                          juce::Justification::centred, 1);
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box) override
    {
        const auto bounds = juce::Rectangle<int> (width, height).toFloat().reduced (0.5f);
        const float corner = juce::jmin (6.0f, bounds.getHeight() / 2.0f);
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (box.findColour (juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle (bounds, corner, 1.0f);

        // small chevron on the right
        const float cx = static_cast<float> (width) - 14.0f, cy = static_cast<float> (height) * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath (cx - 4.0f, cy - 2.0f);
        arrow.lineTo (cx, cy + 2.0f);
        arrow.lineTo (cx + 4.0f, cy - 2.0f);
        g.setColour (box.findColour (juce::ComboBox::arrowColourId).withAlpha (box.isEnabled() ? 1.0f : 0.4f));
        g.strokePath (arrow, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override { return font (juce::jmin (14.0f, static_cast<float> (box.getHeight()) * 0.58f)); }

    void positionComboBoxText (juce::ComboBox& box, juce::Label& label) override
    {
        label.setBounds (24, 1, box.getWidth() - 48, box.getHeight() - 2); // centred, clear of the chevron
        label.setFont (getComboBoxFont (box));
        label.setJustificationType (juce::Justification::centred);
    }

    juce::Font getPopupMenuFont() override { return font (13.5f); }

    juce::Label* createSliderTextBox (juce::Slider& slider) override
    {
        auto* label = LookAndFeel_V4::createSliderTextBox (slider);
        label->setFont (font (11.5f));
        label->setColour (juce::Label::textColourId, colours::textSecondary);
        label->setColour (juce::Label::backgroundColourId, juce::Colours::transparentBlack);
        label->setColour (juce::Label::outlineColourId, juce::Colours::transparentBlack);
        return label;
    }

    juce::Slider::SliderLayout getSliderLayout (juce::Slider& slider) override
    {
        // knob on top, value line below (the name label sits above, outside the slider)
        juce::Slider::SliderLayout layout;
        auto r = slider.getLocalBounds();
        layout.textBoxBounds = r.removeFromBottom (14);
        layout.sliderBounds = r;
        return layout;
    }
};
} // namespace ui
