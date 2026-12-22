#include "Controls.h"
#include "PresetBrowser.h"
#include "../Parameters.h"

using namespace Theme;

//==============================================================================
PresetBar::PresetBar (PresetManager& pm) : presets (pm)
{
    for (auto* b : { &prevButton, &nextButton, &nameButton, &saveButton, &menuButton })
    {
        addAndMakeVisible (*b);
        b->setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    prevButton.setTooltip ("Previous preset (factory presets, or yours when a preset of yours is loaded)");
    nextButton.setTooltip ("Next preset (factory presets, or yours when a preset of yours is loaded)");
    nameButton.setTooltip ("Browse and search presets, star your favourites");
    saveButton.setTooltip ("Save preset (factory presets are saved as a new user preset)");
    menuButton.setTooltip ("Preset actions");

    prevButton.onClick = [this] { presets.loadPreviousPreset (userBank); refresh(); };
    nextButton.onClick = [this] { presets.loadNextPreset (userBank); refresh(); };
    nameButton.onClick = [this] { showBrowser(); };
    menuButton.onClick = [this] { showActionsMenu(); };
    saveButton.onClick = [this]
    {
        const auto name = presets.getCurrentPresetName();
        if (presets.isUserPreset (name))
        {
            presets.saveUserPreset (name);
            refresh();
        }
        else
        {
            saveAs();
        }
    };

    refresh();
}

void PresetBar::refresh()
{
    const auto name = presets.getCurrentPresetName();
    const bool dirty = presets.isDirty();
    if (name != shownName || dirty != shownDirty)
    {
        // The bank follows a newly loaded preset (browsing, saving, host state restore).
        if (name != shownName)
            userBank = presets.isUserPreset (name);

        shownName = name;
        shownDirty = dirty;
        nameButton.setButtonText (dirty ? name + " *" : name);
        const auto description = presets.getPresetDescription (name);
        nameButton.setTooltip (description.isNotEmpty() ? description : juce::String ("Browse and search presets, star your favourites"));
    }
}

void PresetBar::resized()
{
    auto r = getLocalBounds();
    const int h = r.getHeight();
    prevButton.setBounds (r.removeFromLeft (h));
    r.removeFromLeft (4);
    menuButton.setBounds (r.removeFromRight (h + 6));
    r.removeFromRight (4);
    saveButton.setBounds (r.removeFromRight (64));
    r.removeFromRight (4);
    nextButton.setBounds (r.removeFromRight (h));
    r.removeFromRight (4);
    nameButton.setBounds (r);
}

void PresetBar::paint (juce::Graphics&) {}

void PresetBar::showBrowser()
{
    // inside the panel (so it scales with the UI), under the preset name
    auto* parent = getParentComponent();
    if (parent == nullptr)
        return;
    auto browser = std::make_unique<PresetBrowser> (presets);
    browser->setSize (460, juce::jmin (470, parent->getHeight() - 70));   // the compact window is low
    auto* raw = browser.get();
    auto& box = juce::CallOutBox::launchAsynchronously (std::move (browser), parent->getLocalArea (&nameButton, nameButton.getLocalBounds()), parent);
    juce::Component::SafePointer<juce::CallOutBox> safeBox (&box);
    raw->onLoaded = [bar = juce::Component::SafePointer<PresetBar> (this)] { if (bar != nullptr) bar->refresh(); };
    raw->onClose = [safeBox] { if (safeBox != nullptr) safeBox->dismiss(); };
}

void PresetBar::showActionsMenu()
{
    const auto current = presets.getCurrentPresetName();
    juce::PopupMenu menu;
    menu.addItem ("Save As...", [this] { saveAs(); });
    menu.addItem ("Delete", presets.isUserPreset (current), false, [this] { confirmDelete(); });
    menu.addSeparator();
    menu.addItem ("Import Preset...", [this] { importPreset(); });
    menu.addItem ("Export Preset...", [this] { exportPreset(); });
    menu.addItem ("Open Presets Folder", [] { PresetManager::getPresetsDirectory().startAsProcess(); });
    menu.addSeparator();
    menu.addItem ("Reset to Init", [this] { presets.loadPreset ("Init"); refresh(); });
    if (extraMenuItems != nullptr)
    {
        menu.addSeparator();
        extraMenuItems (menu);
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton).withDeletionCheck (*this));
}

void PresetBar::saveAs()
{
    auto* window = new juce::AlertWindow ("Save Preset", "Enter a name for the preset:", juce::MessageBoxIconType::NoIcon, this);
    auto initial = presets.getCurrentPresetName();
    if (presets.isFactoryPreset (initial))
        initial = initial == "Init" ? juce::String ("My Preset") : initial + " (edit)";

    window->addTextEditor ("name", initial);
    window->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<PresetBar> safe (this);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([safe, window] (int result)
    {
        if (result == 1 && safe != nullptr)
        {
            // the name it is really saved under: that is the one that may exist already
            const auto name = PresetManager::sanitiseName (window->getTextEditorContents ("name"));
            auto save = [safe, name]
            {
                if (! safe->presets.saveUserPreset (name))
                    juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Preset",
                                                            "\"" + name + "\" could not be saved. Is the presets folder writable?");
                safe->refresh();
            };
            if (name.isEmpty())
                return;
            if (safe->presets.isFactoryPreset (name))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Save Preset",
                                                        "\"" + name + "\" is a factory preset name. Please choose another name.");
            else if (safe->presets.isUserPreset (name) && name != safe->presets.getCurrentPresetName())
                juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Save Preset",
                                                    "A preset named \"" + name + "\" already exists. Replace it?", "Replace", "Cancel",
                                                    safe.getComponent(),
                                                    juce::ModalCallbackFunction::create ([safe, save] (int replace)
                                                    {
                                                        if (replace == 1 && safe != nullptr)
                                                            save();
                                                    }));
            else
                save();
        }
    }), true);
}

void PresetBar::confirmDelete()
{
    const auto name = presets.getCurrentPresetName();
    if (! presets.isUserPreset (name))
        return;

    juce::Component::SafePointer<PresetBar> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Delete Preset",
                                        "Delete \"" + name + "\"? This cannot be undone.", "Delete", "Cancel", this,
                                        juce::ModalCallbackFunction::create ([safe, name] (int result)
                                        {
                                            if (result == 1 && safe != nullptr)
                                            {
                                                safe->presets.deleteUserPreset (name);
                                                safe->refresh();
                                            }
                                        }));
}

void PresetBar::importPreset()
{
    chooser = std::make_unique<juce::FileChooser> ("Import Swarmness preset", PresetManager::getPresetsDirectory(),
                                                   "*" + PresetManager::extension);
    juce::Component::SafePointer<PresetBar> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              if (! safe->presets.importPreset (fc.getResult()))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Import",
                                                                          "This file is not a valid Swarmness preset, or the presets folder is not writable.");
                              safe->refresh();
                          });
}

void PresetBar::exportPreset()
{
    const auto file = juce::File::getSpecialLocation (juce::File::userDesktopDirectory)
                          .getChildFile (juce::File::createLegalFileName (presets.getCurrentPresetName()) + PresetManager::extension);
    chooser = std::make_unique<juce::FileChooser> ("Export Swarmness preset", file, "*" + PresetManager::extension);
    juce::Component::SafePointer<PresetBar> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [safe] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr || fc.getResult() == juce::File()) return;
                              if (! safe->presets.exportPreset (fc.getResult().withFileExtension (PresetManager::extension)))
                                  juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Export",
                                                                          "The preset could not be written there.");
                          });
}
