#include "StandaloneApp.h"

#if JucePlugin_Build_Standalone
 #include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>
 #include "PluginProcessor.h"
 #include "GUI/Theme.h"

namespace
{
    /** Device, single input / output channels, MIDI in, INPUT SOURCE and the feedback guard. */
    class AudioSettingsPanel final : public juce::Component
    {
    public:
        explicit AudioSettingsPanel (juce::StandalonePluginHolder& h)
            : holder (h),
              selector (h.deviceManager, 0, 2, 0, 2, true, false, false, false)
        {
            processor = dynamic_cast<SwarmnessAudioProcessor*> (h.processor.get());

            if (processor != nullptr)
            {
                static const char* names[] { "Auto (follows the signal)", "Left channel", "Right channel", "Stereo" };
                for (int i = 0; i < 4; ++i)
                    sourceBox.addItem (names[i], i + 1);
                sourceBox.setSelectedId ((int) processor->getInputSource() + 1, juce::dontSendNotification);
                sourceBox.onChange = [this]
                {
                    processor->setInputSource ((SwarmnessAudioProcessor::InputSource) (sourceBox.getSelectedId() - 1));
                };
                sourceLabel.setText ("Input source:", juce::dontSendNotification);
                sourceLabel.setJustificationType (juce::Justification::centredRight);
                sourceLabel.attachToComponent (&sourceBox, true);
                addAndMakeVisible (sourceBox);
            }

            if (holder.getProcessorHasPotentialFeedbackLoop())
            {
                muteButton.setButtonText ("Mute audio input");
                muteButton.setClickingTogglesState (true);
                muteButton.getToggleStateValue().referTo (holder.getMuteInputValue());
                muteLabel.setText ("Feedback loop:", juce::dontSendNotification);
                muteLabel.setJustificationType (juce::Justification::centredRight);
                muteLabel.attachToComponent (&muteButton, true);
                addAndMakeVisible (muteButton);
            }

            addAndMakeVisible (selector);
            setSize (520, 600);
            fitToSelector();
        }

        void paint (juce::Graphics& g) override   { g.fillAll (Theme::Colours::panel); }

        void resized() override
        {
            const juce::ScopedValueSetter<bool> scope (resizing, true);
            auto r = getLocalBounds();
            selector.setBounds (r.removeFromTop (juce::jmax (0, r.getHeight() - extraHeight())));
            r.removeFromTop (gap());
            const auto row = [&] { auto x = r.removeFromTop (selector.getItemHeight()); r.removeFromTop (gap()); return x; };
            if (processor != nullptr)
                sourceBox.setBounds (row().withTrimmedLeft (getWidth() * 35 / 100).withWidth (getWidth() * 50 / 100));
            if (holder.getProcessorHasPotentialFeedbackLoop())
                muteButton.setBounds (row().withTrimmedLeft (getWidth() * 35 / 100).withWidth (getWidth() * 60 / 100));
        }

        void childBoundsChanged (juce::Component* c) override
        {
            if (! resizing && c == &selector)
                fitToSelector();
        }

    private:
        int gap() const              { return selector.getItemHeight() / 2; }
        int extraHeight() const
        {
            const int rows = (processor != nullptr ? 1 : 0) + (holder.getProcessorHasPotentialFeedbackLoop() ? 1 : 0);
            return gap() + rows * (selector.getItemHeight() + gap());
        }
        void fitToSelector()         { setSize (getWidth(), selector.getHeight() + extraHeight()); }

        juce::StandalonePluginHolder& holder;
        SwarmnessAudioProcessor* processor = nullptr;
        juce::AudioDeviceSelectorComponent selector;
        juce::ComboBox sourceBox;
        juce::Label sourceLabel, muteLabel;
        juce::ToggleButton muteButton;
        bool resizing = false;
    };

    void launchSettings (juce::StandalonePluginHolder& holder)
    {
        juce::DialogWindow::LaunchOptions o;
        o.content.setOwned (new AudioSettingsPanel (holder));
        o.dialogTitle = "Audio/MIDI Settings";
        o.dialogBackgroundColour = Theme::Colours::panel;
        o.escapeKeyTriggersCloseButton = true;
        o.useNativeTitleBar = true;
        o.resizable = false;
        o.launchAsync();
    }

    /** JUCE's window with the Options menu (and the muted-input bar's Settings button) opening our dialog. */
    class SwarmnessWindow final : public juce::StandaloneFilterWindow,
                                  private juce::ComponentListener
    {
    public:
        using juce::StandaloneFilterWindow::StandaloneFilterWindow;

        /** The muted-input notification's "Settings..." calls JUCE's own dialog: hide it, put ours in its place. */
        void takeOverNotificationButton()
        {
            if (auto* content = getContentComponent())
                if ((jucesSettings = findButton (*content, "Settings...")) != nullptr)
                    if (auto* parent = jucesSettings->getParentComponent())
                    {
                        ourSettings.setButtonText (jucesSettings->getButtonText());
                        ourSettings.onClick = [this] { launchSettings (*pluginHolder); };
                        parent->addAndMakeVisible (ourSettings);
                        jucesSettings->setVisible (false);
                        jucesSettings->addComponentListener (this);
                        ourSettings.setBounds (jucesSettings->getBounds());
                    }
        }

        ~SwarmnessWindow() override
        {
            if (jucesSettings != nullptr)
                jucesSettings->removeComponentListener (this);
        }

    private:
        static juce::Button* findButton (juce::Component& c, const juce::String& text)
        {
            for (auto* child : c.getChildren())
            {
                if (auto* b = dynamic_cast<juce::TextButton*> (child); b != nullptr && b->getButtonText() == text)
                    return b;
                if (auto* found = findButton (*child, text))
                    return found;
            }
            return nullptr;
        }

        void componentMovedOrResized (juce::Component& c, bool, bool) override   { ourSettings.setBounds (c.getBounds()); }

        void buttonClicked (juce::Button* b) override
        {
            enum { settings = 1, save, load, reset };
            juce::PopupMenu m;
            m.addItem (settings, "Audio/MIDI Settings...");
            m.addSeparator();
            m.addItem (save, "Save current state...");
            m.addItem (load, "Load a saved state...");
            m.addSeparator();
            m.addItem (reset, "Reset to default state");

            juce::Component::SafePointer<SwarmnessWindow> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (b), [safe] (int result)
            {
                if (safe == nullptr)
                    return;
                switch (result)
                {
                    case settings: launchSettings (*safe->pluginHolder); break;
                    case save:     safe->pluginHolder->askUserToSaveState(); break;
                    case load:     safe->pluginHolder->askUserToLoadState(); break;
                    case reset:    safe->resetToDefaultState(); safe->takeOverNotificationButton(); break;   // (its content is new)
                    default: break;
                }
            });
        }

        juce::Component::SafePointer<juce::Button> jucesSettings;
        juce::TextButton ourSettings;
    };
}

void StandaloneShell::showAudioSettings()
{
    if (auto* holder = juce::StandalonePluginHolder::getInstance())
        launchSettings (*holder);
}

 #if JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
namespace
{
    /** JUCE's StandaloneFilterApp, creating SwarmnessWindow. */
    class SwarmnessStandaloneApp final : public juce::JUCEApplication
    {
    public:
        SwarmnessStandaloneApp()
        {
            juce::PropertiesFile::Options options;
            options.applicationName     = juce::CharPointer_UTF8 (JucePlugin_Name);
            options.filenameSuffix      = ".settings";
            options.osxLibrarySubFolder = "Application Support";
           #if JUCE_LINUX || JUCE_BSD
            options.folderName          = "~/.config";
           #else
            options.folderName          = "";
           #endif
            appProperties.setStorageParameters (options);
        }

        const juce::String getApplicationName() override              { return juce::CharPointer_UTF8 (JucePlugin_Name); }
        const juce::String getApplicationVersion() override           { return JucePlugin_VersionString; }
        bool moreThanOneInstanceAllowed() override                    { return true; }
        void anotherInstanceStarted (const juce::String&) override    {}

        void initialise (const juce::String&) override
        {
            if (juce::Desktop::getInstance().getDisplays().displays.isEmpty())
            {
                pluginHolder = createPluginHolder();
                return;
            }

            mainWindow = std::make_unique<SwarmnessWindow> (getApplicationName(),
                                                            juce::LookAndFeel::getDefaultLookAndFeel().findColour (juce::ResizableWindow::backgroundColourId),
                                                            createPluginHolder());
            mainWindow->takeOverNotificationButton();
            mainWindow->setVisible (true);
        }

        void shutdown() override
        {
            pluginHolder = nullptr;
            mainWindow = nullptr;
            appProperties.saveIfNeeded();
        }

        void systemRequestedQuit() override
        {
            if (pluginHolder != nullptr)
                pluginHolder->savePluginState();
            if (mainWindow != nullptr)
                mainWindow->pluginHolder->savePluginState();

            if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents())
                juce::Timer::callAfterDelay (100, [] { if (auto* app = juce::JUCEApplicationBase::getInstance()) app->systemRequestedQuit(); });
            else
                quit();
        }

    private:
        std::unique_ptr<juce::StandalonePluginHolder> createPluginHolder()
        {
           #ifdef JucePlugin_PreferredChannelConfigurations
            constexpr juce::StandalonePluginHolder::PluginInOuts channels[] { JucePlugin_PreferredChannelConfigurations };
            const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig (channels, juce::numElementsInArray (channels));
           #else
            const juce::Array<juce::StandalonePluginHolder::PluginInOuts> channelConfig;
           #endif
            return std::make_unique<juce::StandalonePluginHolder> (appProperties.getUserSettings(), false, juce::String{},
                                                                   nullptr, channelConfig, false);
        }

        juce::ApplicationProperties appProperties;
        std::unique_ptr<SwarmnessWindow> mainWindow;
        std::unique_ptr<juce::StandalonePluginHolder> pluginHolder;
    };
}

juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication()   { return new SwarmnessStandaloneApp(); }
 #endif

#else
void StandaloneShell::showAudioSettings() {}
#endif
