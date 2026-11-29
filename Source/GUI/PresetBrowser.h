#pragma once

#include <JuceHeader.h>
#include "../Preset/PresetManager.h"

/**
 * The preset browser: opens from the preset name. A search field (name, category and description,
 * every word must match), then the list - FAVOURITES, the factory categories, USER. The star on a
 * row adds / removes a favourite; a click loads the preset; Return loads the first match; Escape closes.
 */
class PresetBrowser : public juce::Component,
                      private juce::ListBoxModel,
                      private juce::TextEditor::Listener
{
public:
    explicit PresetBrowser (PresetManager&);

    std::function<void()> onLoaded;   // after a preset loads
    std::function<void()> onClose;    // asks the owner to close the browser
    void setSearchText (const juce::String& text) { search.setText (text, false); rebuild(); }

    void resized() override;
    void paint (juce::Graphics&) override;
    bool keyPressed (const juce::KeyPress&) override;
    void visibilityChanged() override;

private:
    struct Row { bool header = false; juce::String text, preset; };

    void rebuild();
    void scrollToCurrent();
    void load (int row);

    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override { load (row); }
    juce::String getTooltipForRow (int row) override;
    void textEditorTextChanged (juce::TextEditor&) override { rebuild(); }
    void textEditorReturnKeyPressed (juce::TextEditor&) override;
    void textEditorEscapeKeyPressed (juce::TextEditor&) override { if (onClose) onClose(); }

    juce::Rectangle<int> starArea (int width, int height) const { return { width - height - 6, 0, height, height }; }

    PresetManager& presets;
    juce::TextEditor search;
    juce::ListBox list;
    std::vector<Row> rows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetBrowser)
};
