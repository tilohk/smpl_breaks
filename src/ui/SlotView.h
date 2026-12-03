#pragma once

// One slot column: header (on square, name, dice, loop picker) above the loop's waveform
// with its slice grid, the slice playing now, fading glitch marks and the playhead.
// Empty slots stay quiet (outline and hint); the playing slot gets a light tint.

#include "engine/Loop.h"
#include "library/LoopLibrary.h"
#include "ui/Controls.h"

#include <array>
#include <functional>
#include <vector>

namespace ui
{
class Waveform : public juce::Component
{
public:
    // which glitches fired on a step (bits, as SmplBreaksProcessor::StepMark::Fx)
    enum Fx : unsigned { repeat = 1, reverse = 2, skip = 4, tapeStop = 8, scramble = 16 };

    void setLoop (const engine::Loop* l, const juce::String& statusText)
    {
        status = statusText;
        if (l != loop)
        {
            loop = l;
            computePeaks();
            current = { -1.0f, -1.0f };
            for (auto& m : marks)
                m.life = 0.0f;
        }
        repaint();
    }

    void setEnabledLook (bool on)
    {
        if (on != enabledLook)
        {
            enabledLook = on;
            repaint();
        }
    }

    void setPlayhead (float position) // 0..1, < 0 = none
    {
        if (std::abs (position - playhead) > 1e-4f)
        {
            const bool wasPlaying = playhead >= 0.0f;
            const auto oldX = xFor (playhead), newX = xFor (position);
            playhead = position;
            if (wasPlaying != (playhead >= 0.0f))
            {
                if (playhead < 0.0f)
                    current = { -1.0f, -1.0f };
                repaint();
                return;
            }
            if (oldX >= 0) repaint (oldX - 3, 0, 6, getHeight());
            if (newX >= 0) repaint (newX - 3, 0, 6, getHeight());
        }
    }

    // A step started on this slot: its slice (0..1 of the loop) and the glitches it got.
    void addStep (float from, float to, unsigned fx)
    {
        current = { from, to };
        if (fx != 0)
        {
            for (auto& m : marks) // a newer mark on the same slice replaces the old one
                if (std::abs (m.from - from) < 1e-4f)
                    m.life = 0.0f;
            marks[nextMark] = { from, to, fx, 1.0f };
            nextMark = (nextMark + 1) % marks.size();
        }
        repaint();
    }

    // Fades the glitch marks (called by the editor timer).
    void tick (float seconds)
    {
        bool any = false;
        for (auto& m : marks)
            if (m.life > 0.0f)
            {
                m.life = std::max (0.0f, m.life - seconds / markSeconds);
                any = true;
            }
        if (any)
            repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        if (loop == nullptr)
        {
            // empty: quiet, just an outline and a hint
            g.setColour (colours::background);
            g.fillRect (r);
            const float dash[] = { 5.0f, 4.0f };
            juce::Path outline;
            outline.addRoundedRectangle (r.reduced (12.0f), 8.0f);
            juce::Path dashed;
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dash, 2);
            g.setColour (colours::border);
            g.fillPath (dashed);
            g.setFont (font (12.0f));
            g.setColour (colours::textSecondary);
            g.drawFittedText (status == "empty" ? juce::String ("no loop\npick one above or roll the dice") : status,
                              getLocalBounds().reduced (24), juce::Justification::centred, 3);
            return;
        }

        const bool playing = playhead >= 0.0f;
        g.setColour (enabledLook ? colours::surface : colours::background);
        g.fillRect (r);
        if (playing)
        {
            g.setColour (colours::accentTint.withAlpha (0.15f));
            g.fillRect (r);
        }

        // grid: bars, beats and the slice cuts
        const float w = r.getWidth();
        const auto len = static_cast<double> (loop->length());
        if (len > 0.0)
            for (size_t i = 1; i + 1 < loop->sliceStarts.size(); ++i)
            {
                if (i % 4 == 0)
                    continue; // beats are drawn on the grid below
                // slice cuts: short ticks at top and bottom, so the grid reads without noise
                const int x = juce::roundToInt (w * static_cast<float> (loop->sliceStarts[i] / len));
                g.setColour (colours::border);
                g.drawVerticalLine (x, r.getY() + 18.0f, r.getY() + 24.0f);
                g.drawVerticalLine (x, r.getBottom() - 6.0f, r.getBottom());
            }
        if (loop->bars > 0)
        {
            const int beats = loop->bars * 4;
            for (int b = 1; b < beats; ++b)
            {
                const float x = w * static_cast<float> (b) / static_cast<float> (beats);
                g.setColour (b % 4 == 0 ? colours::border : colours::border.withAlpha (0.6f));
                g.drawVerticalLine (juce::roundToInt (x), r.getY(), r.getBottom());
            }
        }

        // the slice playing now
        if (playing && current.second > current.first)
        {
            g.setColour (colours::accent.withAlpha (0.1f));
            g.fillRect (spanOf (current.first, current.second));
        }

        // glitch marks, fading
        for (auto& m : marks)
            if (m.life > 0.0f)
            {
                const auto span = spanOf (m.from, m.to);
                g.setColour ((m.fx & skip) != 0 ? colours::background.withAlpha (0.8f * m.life)
                                                : colours::accent.withAlpha (0.25f * m.life));
                g.fillRect (span);
            }

        if (! peaks.empty())
        {
            g.setColour (enabledLook ? colours::text : colours::border.darker (0.15f));
            const float mid = r.getCentreY(), half = r.getHeight() * 0.42f;
            const int width = getWidth();
            for (int x = 0; x < width; ++x)
            {
                const auto i = static_cast<size_t> (x) * peaks.size() / static_cast<size_t> (width);
                const auto [lo, hi] = peaks[i];
                g.fillRect (static_cast<float> (x), mid - hi * half, 1.0f, juce::jmax (1.0f, (hi - lo) * half));
            }
        }

        // the newest mark's tag, on top of the waveform (slices are narrow: one at a time)
        g.setFont (font (10.0f, true));
        if (const auto& m = marks[(nextMark + marks.size() - 1) % marks.size()]; m.life > 0.0f)
            {
                const auto span = spanOf (m.from, m.to);
                g.setColour (colours::accent.withAlpha (m.life));
                g.drawText (tagOf (m.fx), juce::Rectangle<float> (span.getX() + 2.0f, r.getBottom() - 22.0f, 60.0f, 14.0f),
                            juce::Justification::centredLeft);
            }

        g.setFont (font (11.0f));
        g.setColour (colours::textSecondary);
        g.drawText (juce::String (loop->bpm, 1) + " BPM  " + juce::String (loop->bars) + (loop->bars == 1 ? " bar" : " bars"),
                    getLocalBounds().reduced (6, 4), juce::Justification::topLeft);

        if (const int x = xFor (playhead); x >= 0)
        {
            g.setColour (colours::accent);
            g.fillRect (static_cast<float> (x) - 1.0f, 0.0f, 2.0f, r.getHeight());
        }
    }

    void resized() override { computePeaks(); }

private:
    static constexpr float markSeconds = 0.9f;

    struct Mark
    {
        float from = 0.0f, to = 0.0f;
        unsigned fx = 0;
        float life = 0.0f;
    };

    static juce::String tagOf (unsigned fx)
    {
        juce::StringArray t;
        if (fx & skip) t.add ("skip");
        if (fx & scramble) t.add ("scr");
        if (fx & reverse) t.add ("rev");
        if (fx & repeat) t.add ("rep");
        if (fx & tapeStop) t.add ("tape");
        return t.joinIntoString (" ");
    }

    juce::Rectangle<float> spanOf (float from, float to) const
    {
        const float w = static_cast<float> (getWidth());
        const float x0 = juce::jlimit (0.0f, w, from * w), x1 = juce::jlimit (0.0f, w, to * w);
        return { x0, 0.0f, juce::jmax (1.0f, x1 - x0), static_cast<float> (getHeight()) };
    }

    int xFor (float pos) const { return pos < 0.0f ? -1 : juce::roundToInt (pos * static_cast<float> (getWidth())); }

    void computePeaks()
    {
        peaks.clear();
        if (loop == nullptr || loop->length() == 0 || getWidth() <= 0)
            return;
        // a fixed resolution, independent of the (possibly scaled) width
        const int bins = 1024;
        peaks.resize (bins);
        const auto len = static_cast<size_t> (loop->length());
        float maxAbs = 1e-6f;
        for (int b = 0; b < bins; ++b)
        {
            const size_t from = static_cast<size_t> (b) * len / bins, to = std::max (from + 1, static_cast<size_t> (b + 1) * len / bins);
            float lo = 0.0f, hi = 0.0f;
            for (size_t i = from; i < to && i < len; ++i)
            {
                const float v = 0.5f * (loop->left[i] + (loop->right.empty() ? loop->left[i] : loop->right[i]));
                lo = std::min (lo, v);
                hi = std::max (hi, v);
            }
            peaks[static_cast<size_t> (b)] = { lo, hi };
            maxAbs = std::max (maxAbs, std::max (-lo, hi));
        }
        for (auto& p : peaks) // normalise so quiet loops are readable too
        {
            p.first /= maxAbs;
            p.second /= maxAbs;
        }
    }

    const engine::Loop* loop = nullptr;
    std::vector<std::pair<float, float>> peaks;
    juce::String status;
    bool enabledLook = true;
    float playhead = -1.0f;
    std::pair<float, float> current { -1.0f, -1.0f };
    std::array<Mark, 24> marks {};
    size_t nextMark = 0;
};

class SlotView : public juce::Component
{
public:
    SlotView (APVTS& state, const char* slotOnId, int index)
        : square (state, slotOnId), dice (IconButton::Icon::dice, "Random loop")
    {
        name.setText ("Slot " + juce::String (index + 1), juce::dontSendNotification);
        name.setFont (font (15.0f));
        name.setJustificationType (juce::Justification::centred);
        addAndMakeVisible (square);
        addAndMakeVisible (name);
        addAndMakeVisible (dice);
        addAndMakeVisible (picker);
        addAndMakeVisible (wave);
        picker.setTextWhenNothingSelected ("(empty)");
        picker.onChange = [this] {
            if (onPick)
                onPick (picker.getSelectedId());
        };
        dice.onClick = [this] {
            if (onDice)
                onDice();
        };
        square.onStateChange = [this] { wave.setEnabledLook (square.getToggleState()); };
        wave.setEnabledLook (square.getToggleState());
    }

    // Fills the picker: loops grouped by style in sub-menus. Item id = index in `all` + 1.
    void setLibrary (const std::vector<library::LoopEntry>& all, const juce::String& currentId)
    {
        picker.clear (juce::dontSendNotification);
        auto* root = picker.getRootMenu();
        juce::StringArray styles;
        for (auto& e : all)
            styles.addIfNotAlreadyThere (e.isUser ? juce::String ("user") : e.style);
        int selected = 0;
        for (auto& style : styles)
        {
            juce::PopupMenu sub;
            bool holdsCurrent = false;
            for (size_t k = 0; k < all.size(); ++k)
                if ((all[k].isUser ? juce::String ("user") : all[k].style) == style)
                {
                    const int id = static_cast<int> (k) + 1;
                    const bool isCurrent = all[k].id == currentId;
                    sub.addItem (juce::PopupMenu::Item (all[k].name).setID (id).setTicked (isCurrent));
                    if (isCurrent)
                    {
                        selected = id;
                        holdsCurrent = true;
                    }
                }
            root->addSubMenu (style.substring (0, 1).toUpperCase() + style.substring (1), sub, true, nullptr, holdsCurrent);
        }
        if (selected > 0)
            picker.setSelectedId (selected, juce::dontSendNotification);
        else
            picker.setText (currentId.isEmpty() ? juce::String ("(empty)") : currentId.fromFirstOccurrenceOf (":", false, false),
                            juce::dontSendNotification);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::headerBand);
        g.fillRect (header);
        g.setColour (colours::border);
        g.drawHorizontalLine (header.getBottom() - 1, static_cast<float> (header.getX()), static_cast<float> (header.getRight()));
    }

    void resized() override
    {
        auto r = getLocalBounds();
        header = r.removeFromTop (74);
        auto h = header.reduced (14, 8);
        auto top = h.removeFromTop (30);
        square.setBounds (top.removeFromLeft (30).withSizeKeepingCentre (24, 24));
        dice.setBounds (top.removeFromRight (30).withSizeKeepingCentre (26, 26));
        name.setBounds (top);
        h.removeFromTop (4);
        picker.setBounds (h.withSizeKeepingCentre (h.getWidth(), 26));
        wave.setBounds (r);
    }

    SlotSquare square;
    IconButton dice;
    juce::ComboBox picker;
    Waveform wave;
    std::function<void (int)> onPick; // picker item id (0 = nothing)
    std::function<void()> onDice;

private:
    juce::Label name;
    juce::Rectangle<int> header;
};
} // namespace ui
