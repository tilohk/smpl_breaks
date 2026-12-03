#pragma once

// The smpl_breaks editor:
//   top bar      preset, user folder, rescan, title
//   slot strip   four slots (on, dice, loop picker) over their waveforms + playhead
//   controls     playback ¦ character (two columns, thin lines between) | output
// Everything is laid out at a fixed base size and scaled as a whole when the window is
// resized (fixed aspect ratio).

#include "PluginProcessor.h"
#include "ui/Controls.h"
#include "ui/SlotView.h"
#include "ui/Theme.h"

#include <juce_audio_utils/juce_audio_utils.h>

// The preset menu: factory presets, the user's presets, then Save and the folder. The list
// is rebuilt each time it opens, so presets copied into the folder show up at once.
class PresetBox : public juce::ComboBox
{
public:
    static constexpr int userBase = 1000, saveId = 2000, folderId = 2001;

    explicit PresetBox (SmplBreaksProcessor& p) : proc (p)
    {
        setTooltip ("Presets");
        onChange = [this] { picked (getSelectedId()); };
        showName();
    }

    void showPopup() override
    {
        clear (juce::dontSendNotification);
        auto* menu = getRootMenu();
        const auto current = proc.getPresetName();
        menu->addSectionHeader ("Factory");
        const auto& factory = presets::factory();
        for (size_t i = 0; i < factory.size(); ++i)
            menu->addItem (juce::PopupMenu::Item (factory[i].name).setID (static_cast<int> (i) + 1));
        userFiles = proc.getUserPresets();
        menu->addSectionHeader ("User");
        if (userFiles.isEmpty())
            menu->addItem (juce::PopupMenu::Item ("(none saved yet)").setEnabled (false));
        for (int i = 0; i < userFiles.size(); ++i)
            menu->addItem (juce::PopupMenu::Item (userFiles[i].getFileNameWithoutExtension()).setID (userBase + i));
        menu->addSeparator();
        menu->addItem (juce::PopupMenu::Item ("Save preset...").setID (saveId));
        menu->addItem (juce::PopupMenu::Item ("Show preset folder").setID (folderId));
        showName();
        juce::ComboBox::showPopup();
    }

    // shows the current preset's name (after a load, save or state restore)
    void showName()
    {
        const auto name = proc.getPresetName();
        setText (name.isNotEmpty() ? name : juce::String ("Init"), juce::dontSendNotification);
    }

private:
    void picked (int id)
    {
        if (id >= 1 && id <= static_cast<int> (presets::factory().size()))
            proc.loadFactoryPreset (id - 1);
        else if (id >= userBase && id < userBase + userFiles.size())
            proc.loadUserPreset (userFiles[id - userBase]);
        else if (id == saveId)
            askName();
        else if (id == folderId)
        {
            presets::userDir().createDirectory();
            presets::userDir().startAsProcess();
        }
        showName();
    }

    void askName()
    {
        auto* window = new juce::AlertWindow ("Save preset", "Name:", juce::MessageBoxIconType::NoIcon, this);
        window->addTextEditor ("name", proc.getPresetName());
        window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        juce::Component::SafePointer<PresetBox> self (this);
        window->enterModalState (true, juce::ModalCallbackFunction::create ([self, window] (int result) {
                                     if (self == nullptr || result != 1)
                                         return;
                                     const auto name = window->getTextEditorContents ("name");
                                     if (! self->proc.saveUserPreset (name))
                                         juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save preset",
                                                                                 "Could not save \"" + name + "\".");
                                     self->showName();
                                 }),
                                 true);
    }

    SmplBreaksProcessor& proc;
    juce::Array<juce::File> userFiles;
};

class SmplBreaksEditor : public juce::AudioProcessorEditor,
                         private juce::ChangeListener,
                         private juce::Timer
{
public:
    static constexpr int baseWidth = 1100, baseHeight = 740;

    explicit SmplBreaksEditor (SmplBreaksProcessor& p)
        : AudioProcessorEditor (p), proc (p), content (p)
    {
        addAndMakeVisible (content);
        setLookAndFeel (&lnf); // after adding: reaches every child (and rebuilds knob text boxes)
        for (int i = 0; i < params::numSlots; ++i)
        {
            auto& slot = *content.slots[static_cast<size_t> (i)];
            slot.onPick = [this, i] (int itemId) {
                const auto& all = proc.getLibrary().all();
                if (itemId >= 1 && itemId <= static_cast<int> (all.size()))
                    proc.setSlotLoop (i, all[static_cast<size_t> (itemId - 1)].id);
            };
            slot.onDice = [this, i] { proc.randomiseSlot (i); };
        }
        content.folderButton.onClick = [this] { chooseUserFolder(); };
        content.rescanButton.onClick = [this] { proc.rescanLibrary(); };
        content.userOnlyButton.onClick = [this] { proc.setDiceUserOnly (content.userOnlyButton.getToggleState()); };

        proc.addChangeListener (this);
        refresh();
        startTimerHz (30);

        setResizable (true, true);
        setResizeLimits (baseWidth * 7 / 10, baseHeight * 7 / 10, baseWidth * 8 / 5, baseHeight * 8 / 5);
        if (auto* c = getConstrainer())
            c->setFixedAspectRatio (static_cast<double> (baseWidth) / baseHeight);
        setSize (baseWidth, baseHeight);
    }

    ~SmplBreaksEditor() override
    {
        proc.removeChangeListener (this);
        setLookAndFeel (nullptr);
    }

    void paint (juce::Graphics& g) override { g.fillAll (ui::colours::background); }

    void resized() override
    {
        content.setBounds (0, 0, baseWidth, baseHeight);
        content.setTransform (juce::AffineTransform::scale (static_cast<float> (getWidth()) / baseWidth));
    }

private:
    struct Content : juce::Component
    {
        explicit Content (SmplBreaksProcessor& p)
            : s (p.apvts),
              preset (p),
              userOnlyButton (ui::IconButton::Icon::userLock, "Dice: user loops only"),
              rescanButton (ui::IconButton::Icon::rescan, "Rescan loop folders"),
              mode (s, params::id::mode, { "Slice-sync", "Repitch" }),
              pitch (s, params::id::pitch, "Pitch", true),
              swing (s, params::id::swing, "Swing"),
              order (s, params::id::order, { "Sequential", "Random" }),
              switchEvery (s, params::id::switchEvery, "Switch"),
              sliceMix (s, params::id::sliceMix, "Slice Mix"),
              halfTime (s, params::id::halfTime, "Half-time"),
              repeat (s, params::id::repeat, "Repeat"),
              repeatRate (s, params::id::repeatRate, "Rate"),
              repeatDecay (s, params::id::repeatDecay, "Decay"),
              repeatPitch (s, params::id::repeatPitch, "Pitch", true),
              reverse (s, params::id::reverse, "Reverse"),
              scramble (s, params::id::scramble, "Scramble"),
              skip (s, params::id::skip, "Skip"),
              tapeStop (s, params::id::tapeStop, "Tape Stop"),
              attack (s, params::id::attack, "Attack", true),
              decay (s, params::id::decay, "Decay", true),
              drive (s, params::id::drive, "Drive"),
              driveType (s, params::id::driveType, { "Tape", "Tube", "Hard" }),
              bits (s, params::id::bits, "Bits", true),
              rate (s, params::id::rate, "Rate", true),
              filterType (s, params::id::filterType, { "LP", "HP", "BP" }),
              cutoff (s, params::id::cutoff, "Cutoff", true),
              resonance (s, params::id::resonance, "Reso"),
              spaceSize (s, params::id::spaceSize, "Size"),
              spaceMix (s, params::id::spaceMix, "Mix"),
              spaceType (s, params::id::spaceType, { "Room", "Plate", "Dub" }),
              output (s, params::id::output, {}, false, true)
        {
            addAndMakeVisible (preset);
            folderButton.setTooltip (library::LoopLibrary::userDir().getFullPathName());
            addAndMakeVisible (folderButton);
            userOnlyButton.setClickingTogglesState (true);
            userOnlyButton.setToggleState (p.getDiceUserOnly(), juce::dontSendNotification);
            addAndMakeVisible (userOnlyButton);
            addAndMakeVisible (rescanButton);
            title.setText ("smpl_breaks", juce::dontSendNotification);
            title.setFont (ui::titleFont (34.0f));
            title.setColour (juce::Label::textColourId, ui::colours::accent);
            title.setJustificationType (juce::Justification::centredRight);
            addAndMakeVisible (title);

            for (int i = 0; i < params::numSlots; ++i)
            {
                slots[static_cast<size_t> (i)] = std::make_unique<ui::SlotView> (s, params::id::slotOn[i], i);
                addAndMakeVisible (*slots[static_cast<size_t> (i)]);
            }

            for (auto* c : std::initializer_list<juce::Component*> {
                     &mode, &pitch, &swing, &order, &switchEvery, &sliceMix,
                     &halfTime, &repeat, &repeatRate, &repeatDecay, &repeatPitch,
                     &reverse, &scramble, &skip, &tapeStop,
                     &attack, &decay, &drive, &driveType, &bits, &rate, &filterType, &cutoff, &resonance,
                     &spaceSize, &spaceMix, &spaceType,
                     &output, &meter })
                addAndMakeVisible (c);
            halfTime.setTooltip ("Pattern at half speed, slices at their own speed");
        }

        void paint (juce::Graphics& g) override
        {
            using namespace ui;
            g.fillAll (colours::background);

            g.setColour (colours::text);
            g.drawRect (slotArea.expanded (1), 1);

            // controls box, output on the header colour
            g.setColour (colours::headerBand);
            g.fillRect (outputArea);
            g.setColour (colours::text);
            g.drawRect (controlArea.expanded (1), 1);
            g.setColour (colours::text.withAlpha (0.6f));
            g.drawVerticalLine (outputArea.getX(), static_cast<float> (outputArea.getY()), static_cast<float> (outputArea.getBottom()));
            // group lines across the section, broken around each group's name
            const auto groupFont = font (11.0f);
            g.setFont (groupFont);
            for (auto& line : groupLines)
            {
                const float y = static_cast<float> (line.area.getCentreY());
                float x = static_cast<float> (line.area.getX());
                for (auto& [name, centreX] : line.captions)
                {
                    const int textW = juce::GlyphArrangement::getStringWidthInt (groupFont, name);
                    const auto text = juce::Rectangle<int> (centreX - textW / 2, line.area.getY(), textW, line.area.getHeight());
                    g.setColour (colours::border.withAlpha (0.8f));
                    g.drawHorizontalLine (juce::roundToInt (y), x, static_cast<float> (text.getX() - 8));
                    g.setColour (colours::textSecondary);
                    g.drawText (name, text.expanded (4, 0), juce::Justification::centred);
                    x = static_cast<float> (text.getRight() + 8);
                }
                g.setColour (colours::border.withAlpha (0.8f));
                g.drawHorizontalLine (juce::roundToInt (y), x, static_cast<float> (line.area.getRight()));
            }
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            // thin solid lines between the slots and between the columns of the controls box
            g.setColour (ui::colours::divider);
            auto line = [&] (int x, juce::Rectangle<int> span) {
                g.drawVerticalLine (x, static_cast<float> (span.getY()), static_cast<float> (span.getBottom()));
            };
            for (int i = 1; i < params::numSlots; ++i)
                line (slots[static_cast<size_t> (i)]->getX(), slotArea);
            for (int x : columnSplits)
                line (x, controlArea.reduced (0, 10));
        }

        void resized() override
        {
            groupLines.clear();
            auto r = getLocalBounds().reduced (16, 0);

            // --- top bar
            auto bar = r.removeFromTop (60).withSizeKeepingCentre (r.getWidth(), 32);
            preset.setBounds (bar.removeFromLeft (250));
            bar.removeFromLeft (20);
            folderButton.setBounds (bar.removeFromLeft (220));
            bar.removeFromLeft (10);
            userOnlyButton.setBounds (bar.removeFromLeft (32));
            bar.removeFromLeft (6);
            rescanButton.setBounds (bar.removeFromLeft (32));
            title.setBounds (bar);

            // --- slots
            slotArea = r.removeFromTop (262);
            const int slotW = slotArea.getWidth() / params::numSlots;
            {
                auto sa = slotArea;
                for (int i = 0; i < params::numSlots; ++i)
                    slots[static_cast<size_t> (i)]->setBounds (i == params::numSlots - 1 ? sa : sa.removeFromLeft (slotW));
            }

            // --- controls: one box with playback (as wide as one slot) and the character
            // controls in two columns, thin lines between them; output on its own
            r.removeFromTop (14);
            controlArea = r.removeFromTop (r.getHeight() - 16);
            auto ca = controlArea;
            outputArea = ca.removeFromRight (140);
            const auto playArea = ca.removeFromLeft (slotW);
            columnSplits = { playArea.getRight() };

            // three rows everywhere, each under a group line (the stacked switches have none)
            const int kw = 84;
            // playback
            {
                auto a = body (playArea);
                const int rowH = a.getHeight() / 3;
                const auto knobsAbove = group (a.removeFromTop (rowH), "playback", { { &pitch, kw }, { &swing, kw } });
                // mode, half-time and order: stacked and alike, as wide as the knobs above and
                // below, centred in the space between them
                const int switchW = 2 * kw, switchH = 28, gap = 12;
                a.removeFromTop (rowH);
                const int knobsBelowTop = a.getY() + groupGap + headH + 2;
                auto stack = juce::Rectangle<int> (a.getX(), knobsAbove.getBottom(), a.getWidth(), knobsBelowTop - knobsAbove.getBottom())
                                 .withSizeKeepingCentre (switchW, 3 * switchH + 2 * gap);
                mode.setBounds (stack.removeFromTop (switchH));
                stack.removeFromTop (gap);
                halfTime.setBounds (stack.removeFromTop (switchH));
                stack.removeFromTop (gap);
                order.setBounds (stack);
                // the chain knobs, level with the other bottom-row knobs (no group line)
                group (a.withTrimmedTop (groupGap + headH), {}, { { &switchEvery, kw }, { &sliceMix, kw } });
            }
            // character: four knobs a row on the left, filter, distortion and space on the right
            {
                auto a = body (ca);
                auto side = a.removeFromRight (2 * kw + segW);
                const int splitGap = 28;
                columnSplits.push_back (a.getRight() - splitGap / 2);
                a.removeFromRight (splitGap);
                const int rowH = a.getHeight() / 3;

                pair (a.removeFromTop (rowH), "transients", { { &attack, kw }, { &decay, kw } }, "crunch", { { &bits, kw }, { &rate, kw } });
                group (a.removeFromTop (rowH), "repeat", { { &repeat, kw }, { &repeatRate, kw }, { &repeatDecay, kw }, { &repeatPitch, kw } });
                group (a.removeFromTop (rowH), "mangle", { { &reverse, kw }, { &scramble, kw }, { &skip, kw }, { &tapeStop, kw } });

                group (side.removeFromTop (rowH), "filter", { { &cutoff, kw }, { &resonance, kw }, { &filterType, segW } });
                group (side.removeFromTop (rowH), "distortion", { { &drive, kw }, { nullptr, 14 }, { &driveType, segW } });
                group (side.removeFromTop (rowH), "space", { { &spaceSize, kw }, { &spaceMix, kw }, { &spaceType, segW } });
            }
            // output: the knob (no name: the group line names it), the meters below
            {
                auto a = body (outputArea);
                const int rowH = a.getHeight() / 3;
                const auto knob = group (a.removeFromTop (rowH), "output", { { nullptr, kw } });
                output.setBounds (knob.withTrimmedTop (16));
                a.removeFromTop (30); // room between the knob and the meters
                meter.setBounds (a.withTrimmedBottom (4));
            }
        }

        static constexpr int headH = 20;      // group name line
        static constexpr int knobH = 92;      // name + knob + value
        static constexpr int knobBodyH = 62;  // the knob itself
        static constexpr int segW = 66;       // a stacked switch next to knobs
        static constexpr int groupGap = 12;   // space above a group name

        static int knobWidth (int available, int count) { return juce::jmin (84, available / juce::jmax (1, count)); }

        // the inside of a column
        static juce::Rectangle<int> body (juce::Rectangle<int> column)
        {
            return column.reduced (14, 0).withTrimmedTop (2).withTrimmedBottom (6);
        }

        struct Item
        {
            juce::Component* component; // knob, stacked switch, or nullptr for a gap
            int width;
        };

        static int spanOf (std::initializer_list<Item> items)
        {
            int w = 0;
            for (auto& it : items)
                w += it.width;
            return w;
        }

        // A group: its controls centred in `area`; a named group has a line across `area`
        // above them, with its name centred over the controls and a gap above. Stacked switches sit level with
        // the knob bodies. Returns the controls' bounds.
        juce::Rectangle<int> group (juce::Rectangle<int> area, const juce::String& name, std::initializer_list<Item> items)
        {
            const int span = spanOf (items);
            const int x0 = area.getX() + (area.getWidth() - span) / 2;
            if (name.isNotEmpty())
            {
                area.removeFromTop (groupGap);
                groupLines.push_back ({ area.removeFromTop (headH), { { name, x0 + span / 2 } } });
            }
            const int y = area.getY() + 2;
            int x = x0;
            for (auto& it : items)
            {
                if (dynamic_cast<ui::Segments*> (it.component) != nullptr)
                    it.component->setBounds (x + 4, y + 16, it.width - 8, knobBodyH);
                else if (it.component != nullptr)
                    it.component->setBounds (x, y, it.width, knobH);
                x += it.width;
            }
            return { x0, y, span, knobH };
        }

        // Two groups side by side in one row, the free space shared around them; named
        // groups share one line with both names.
        void pair (juce::Rectangle<int> area, const juce::String& nameA, std::initializer_list<Item> a,
                   const juce::String& nameB, std::initializer_list<Item> b)
        {
            GroupLine line;
            if (nameA.isNotEmpty() || nameB.isNotEmpty())
            {
                area.removeFromTop (groupGap);
                line.area = area.removeFromTop (headH);
            }
            const int free = juce::jmax (0, area.getWidth() - spanOf (a) - spanOf (b));
            const auto left = group (area.removeFromLeft (spanOf (a) + free / 2), {}, a);
            const auto right = group (area, {}, b);
            if (nameA.isNotEmpty())
                line.captions.push_back ({ nameA, left.getCentreX() });
            if (nameB.isNotEmpty())
                line.captions.push_back ({ nameB, right.getCentreX() });
            if (! line.captions.empty())
                groupLines.push_back (line);
        }

        juce::AudioProcessorValueTreeState& s;
        PresetBox preset;
        juce::TextButton folderButton { "User folder..." };
        ui::IconButton userOnlyButton; // the dice pick only from the user folder
        ui::IconButton rescanButton;
        juce::Label title;
        std::array<std::unique_ptr<ui::SlotView>, params::numSlots> slots;

        ui::Segments mode;
        ui::Knob pitch, swing;
        ui::Segments order;
        ui::Knob switchEvery, sliceMix;
        ui::Toggle halfTime;
        ui::Knob repeat, repeatRate, repeatDecay, repeatPitch, reverse, scramble, skip, tapeStop;
        ui::Knob attack, decay, drive;
        ui::Segments driveType;
        ui::Knob bits, rate;
        ui::Segments filterType;
        ui::Knob cutoff, resonance, spaceSize, spaceMix;
        ui::Segments spaceType;
        ui::Knob output;
        ui::Meter meter;

        juce::Rectangle<int> slotArea, controlArea;
        juce::Rectangle<int> outputArea;
        std::vector<int> columnSplits; // x of the lines between the columns of the controls box
        struct GroupLine
        {
            juce::Rectangle<int> area;
            std::vector<std::pair<juce::String, int>> captions; // name, centre x
        };
        std::vector<GroupLine> groupLines;
    };

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        const auto& all = proc.getLibrary().all();
        for (int i = 0; i < params::numSlots; ++i)
        {
            auto& slot = *content.slots[static_cast<size_t> (i)];
            slot.setLibrary (all, proc.getSlotLoop (i));
            slot.wave.setLoop (proc.getSlotLoopData (i), proc.getSlotStatus (i));
        }
        content.folderButton.setTooltip (library::LoopLibrary::userDir().getFullPathName());
        bool anyUser = false;
        for (const auto& e : all)
            anyUser = anyUser || e.isUser;
        content.userOnlyButton.setTooltip (anyUser ? "Dice: pick only loops from the user folder"
                                                   : "Dice: pick only loops from the user folder (it has no loops yet)");
        content.preset.showName();
    }

    void timerCallback() override
    {
        const auto m = proc.takeMeters();
        content.meter.push (m.left, m.right, m.limiterGain);
        if (content.userOnlyButton.getToggleState() != proc.getDiceUserOnly()) // e.g. after the host restored a project
            content.userOnlyButton.setToggleState (proc.getDiceUserOnly(), juce::dontSendNotification);
        // the cutoff arc shows how far the filter is from open: from the top for LP,
        // from the bottom for HP; BP is never neutral
        const bool lowpass = juce::roundToInt (proc.apvts.getRawParameterValue (params::id::filterType)->load()) == 0;
        auto& cutoffProps = content.cutoff.slider.getProperties();
        if (cutoffProps.contains ("origin") != lowpass)
        {
            if (lowpass)
                cutoffProps.set ("origin", 1.0f);
            else
                cutoffProps.remove ("origin");
            content.cutoff.slider.repaint();
        }

        std::array<SmplBreaksProcessor::StepMark, 64> marks;
        const int numMarks = proc.takeStepMarks (marks.data(), static_cast<int> (marks.size()));
        for (int k = 0; k < numMarks; ++k)
        {
            const auto& mark = marks[static_cast<size_t> (k)];
            if (mark.slot >= 0 && mark.slot < params::numSlots)
                content.slots[static_cast<size_t> (mark.slot)]->wave.addStep (mark.from, mark.to, mark.fx);
        }

        float pos = -1.0f;
        const int playing = proc.getPlayheadSlot (pos);
        for (int i = 0; i < params::numSlots; ++i)
        {
            auto& slot = *content.slots[static_cast<size_t> (i)];
            slot.wave.setPlayhead (i == playing ? pos : -1.0f);
            slot.wave.setEnabledLook (slot.square.getToggleState());
            slot.wave.tick (1.0f / 30.0f);
        }
    }

    void chooseUserFolder()
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose your breaks folder", library::LoopLibrary::userDir());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                              [this] (const juce::FileChooser& fc) {
                                  const auto dir = fc.getResult();
                                  if (dir.isDirectory())
                                  {
                                      library::LoopLibrary::setUserDir (dir);
                                      proc.rescanLibrary();
                                  }
                              });
    }

    SmplBreaksProcessor& proc;
    ui::LookAndFeel lnf;
    Content content;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SmplBreaksEditor)
};
