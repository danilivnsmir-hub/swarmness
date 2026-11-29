#include "PresetBrowser.h"
#include "Ink.h"
#include "Theme.h"

using namespace Theme;

PresetBrowser::PresetBrowser (PresetManager& pm) : presets (pm)
{
    search.setTextToShowWhenEmpty ("Search presets (name, category, description)", Colours::textFaint);
    search.setFont (font (15.0f));
    search.setColour (juce::TextEditor::backgroundColourId, Colours::inset);
    search.setColour (juce::TextEditor::outlineColourId, Colours::panelBorder);
    search.setColour (juce::TextEditor::focusedOutlineColourId, Colours::accent);
    search.setColour (juce::TextEditor::textColourId, Colours::text);
    search.addListener (this);
    addAndMakeVisible (search);

    list.setModel (this);
    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setOutlineThickness (0);
    list.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, Colours::accent.withAlpha (0.55f));
    addAndMakeVisible (list);

    setWantsKeyboardFocus (true);
    rebuild();
}

void PresetBrowser::visibilityChanged()
{
    if (isShowing())
    {
        rebuild();
        search.grabKeyboardFocus();
    }
}

void PresetBrowser::rebuild()
{
    auto words = juce::StringArray::fromTokens (search.getText().toLowerCase(), " ", "");
    words.removeEmptyStrings();
    // the blocks go by their own names in the descriptions: what they are is searchable too
    static const std::pair<const char*, const char*> synonyms[] {
        { "crypt", "reverb" }, { "room", "reverb" }, { "plate", "reverb" }, { "hall", "reverb" }, { "abyss", "reverb" },
        { "spring", "reverb" }, { "chamber", "reverb" }, { "bloom", "reverb" }, { "gated", "reverb" }, { "shimmer", "reverb pitch" },
        { "haunt", "delay echo" }, { "tape", "delay echo" }, { "ping-pong", "delay echo stereo" }, { "slap", "delay echo" },
        { "swarm", "chorus modulation" }, { "wings", "tremolo gate stutter" }, { "smoke", "fuzz distortion" },
        { "wasp", "overdrive drive boost" }, { "shift", "pitch octave" }, { "hive", "harmony harmonizer delay echo" },
        { "honey", "compressor sustain" }, { "comb", "eq equalizer" }, { "carve", "eq equalizer filter" },
        { "velvet", "clean" }, { "brit", "crunch" }, { "steel", "lead metal high gain" } };
    auto matches = [&] (const juce::String& name, const juce::String& category)
    {
        auto hay = (name + " " + category + " " + presets.getPresetDescription (name)).toLowerCase();
        for (const auto& [word, adds] : synonyms)
            if (hay.contains (word))
                hay << " " << adds;
        for (const auto& w : words)
            if (! hay.contains (w))
                return false;
        return true;
    };

    rows.clear();
    auto section = [&] (const juce::String& title, const juce::StringArray& names, const juce::String& category)
    {
        bool first = true;
        for (const auto& n : names)
            if (matches (n, category))
            {
                if (first) rows.push_back ({ true, title, {} });
                first = false;
                rows.push_back ({ false, n, n });
            }
    };
    section ("FAVOURITES", presets.getFavourites(), "favourite");
    for (const auto& category : presets.getFactoryCategories())
        section (category.toUpperCase(), presets.getFactoryPresetNames (category), category);
    section ("USER", presets.getUserPresetNames(), "user");

    list.updateContent();
    list.repaint();
    if (words.isEmpty())
        scrollToCurrent();
    else
        list.scrollToEnsureRowIsOnscreen (0);
}

void PresetBrowser::scrollToCurrent()
{
    // the current preset in view (its first appearance: in FAVOURITES if it is one), the list's top if it is near
    for (int i = 0; i < (int) rows.size(); ++i)
        if (! rows[(size_t) i].header && rows[(size_t) i].preset == presets.getCurrentPresetName())
        {
            list.scrollToEnsureRowIsOnscreen (0);
            list.scrollToEnsureRowIsOnscreen (i);
            return;
        }
    list.scrollToEnsureRowIsOnscreen (0);
}

void PresetBrowser::load (int row)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header)
        return;
    presets.loadPreset (rows[(size_t) row].preset);
    list.repaint();
    if (onLoaded) onLoaded();
}

void PresetBrowser::textEditorReturnKeyPressed (juce::TextEditor&)
{
    for (int i = 0; i < (int) rows.size(); ++i)
        if (! rows[(size_t) i].header)
        {
            load (i);
            if (onClose) onClose();
            return;
        }
}

bool PresetBrowser::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose) onClose();
        return true;
    }
    return false;
}

void PresetBrowser::resized()
{
    auto r = getLocalBounds().reduced (10);
    search.setBounds (r.removeFromTop (30));
    r.removeFromTop (8);
    list.setBounds (r);
    if (search.isEmpty())
        scrollToCurrent();
}

void PresetBrowser::paint (juce::Graphics& g)
{
    // an inked panel with a honey rim inside
    const auto r = getLocalBounds().toFloat().reduced (1.5f);
    g.setColour (juce::Colour (0xff15100c));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (Ink::ink);
    g.drawRoundedRectangle (r, 6.0f, 3.0f);
    g.setColour (Colours::accent.withAlpha (0.55f));
    g.drawRoundedRectangle (r.reduced (3.0f), 4.0f, 1.2f);
}

void PresetBrowser::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool)
{
    if (row < 0 || row >= (int) rows.size())
        return;
    const auto& r = rows[(size_t) row];
    if (r.header)
    {
        g.setFont (displayFont (15.0f));
        g.setColour (Colours::accent);
        g.drawText (Theme::headingText (r.text), 8, 0, width - 16, height, juce::Justification::bottomLeft, true);
        return;
    }
    const bool current = r.preset == presets.getCurrentPresetName();
    if (current)
    {
        // the current preset: a honey plate with dark lettering
        const auto plate = juce::Rectangle<float> (4.0f, 2.0f, (float) width - 8.0f, (float) height - 4.0f);
        g.setGradientFill (Ink::honey (plate));
        g.fillRoundedRectangle (plate, 3.0f);
        g.setColour (Ink::ink);
        g.drawRoundedRectangle (plate, 3.0f, 1.6f);
    }
    g.setFont (font (15.0f, current));
    g.setColour (current ? Ink::ink : Ink::bone);
    g.drawText (r.text, 18, 0, width - height - 30, height, juce::Justification::centredLeft, true);

    // the star: filled = a favourite
    const auto star = starArea (width, height).toFloat().reduced (5.0f);
    juce::Path p;
    p.addStar (star.getCentre(), 5, star.getWidth() * 0.22f, star.getWidth() * 0.5f, -juce::MathConstants<float>::halfPi);
    if (presets.isFavourite (r.preset))
    {
        g.setColour (current ? Ink::ink : Colours::accentBright);
        g.fillPath (p);
    }
    else
    {
        g.setColour (Colours::textFaint);
        g.strokePath (p, juce::PathStrokeType (1.1f));
    }
}

void PresetBrowser::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header)
        return;
    const auto& r = rows[(size_t) row];
    if (starArea (list.getVisibleRowWidth(), list.getRowHeight()).contains (e.getPosition().withY (list.getRowHeight() / 2)))
    {
        presets.setFavourite (r.preset, ! presets.isFavourite (r.preset));
        rebuild();
        return;
    }
    load (row);
}

juce::String PresetBrowser::getTooltipForRow (int row)
{
    if (row < 0 || row >= (int) rows.size() || rows[(size_t) row].header)
        return {};
    return presets.getPresetDescription (rows[(size_t) row].preset);
}
