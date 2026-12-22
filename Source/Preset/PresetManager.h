#pragma once

#include <JuceHeader.h>
#include <functional>
#include <map>
#include <array>

/**
 * Factory + user preset handling.
 *
 * Presets are JSON files (.swpreset) that store parameter values in real units, keyed by
 * parameter ID. Unknown IDs are ignored and missing IDs fall back to defaults, so presets
 * remain compatible across versions. Loading/saving happens on the message thread;
 * the name/snapshot accessors are thread-safe.
 */
class PresetManager
{
public:
    explicit PresetManager (juce::AudioProcessorValueTreeState& apvts);

    static const juce::String extension;

    juce::StringArray getFactoryPresetNames() const;
    juce::StringArray getFactoryCategories() const;                          // in display order
    juce::StringArray getFactoryPresetNames (const juce::String& category) const;
    juce::String getPresetDescription (const juce::String& name) const;     // empty for user presets
    juce::StringArray getUserPresetNames() const;
    juce::StringArray getAllPresetNames() const;   // factory first, then user

    bool isFactoryPreset (const juce::String& name) const;

    /** Favourites (factory or user presets, by name), kept in the presets folder (message thread). */
    bool isFavourite (const juce::String& name) const;
    void setFavourite (const juce::String& name, bool favourite);
    juce::StringArray getFavourites() const;
    bool isUserPreset (const juce::String& name) const;

    bool loadPreset (const juce::String& name);
    /** Undo / redo (set by the processor): a preset load is one step, a scene switch is not recorded. */
    class UndoHistory* undo = nullptr;
    /** Step through one bank (factory or user). From outside that bank, lands on its first/last preset. */
    void loadNextPreset (bool userBank);
    void loadPreviousPreset (bool userBank);

    /** Saves (over a preset of that name). False when nothing was written: a factory preset's name, or the disk refused. */
    bool saveUserPreset (const juce::String& name);
    /** The name a preset is really saved under (characters a file cannot have go, 64 at most). */
    static juce::String sanitiseName (const juce::String& name);
    bool deleteUserPreset (const juce::String& name);

    bool importPreset (const juce::File& file);
    bool exportPreset (const juce::File& file);

    juce::String getCurrentPresetName() const;
    bool isDirty() const;

    /** Called after the host restores plug-in state. */
    void restoreFromState (const juce::String& presetName);

    //==============================================================================
    /**
     * Scenes: every preset holds up to four versions of its sound (A..D). Edits belong to the
     * scene you are in; a scene you enter for the first time starts as a copy of the one you
     * came from. The chain order / routing is shared by all scenes. Message thread, except that
     * hosts may save the session (scenesToVar) from any thread: the scenes are guarded by `lock`.
     */
    static constexpr int kScenes = 4;
    void selectScene (int index);
    int getCurrentScene() const { const juce::ScopedLock sl (lock); return currentScene; }
    bool isSceneUsed (int index) const;
    /** Copies the scene you are in over another one. */
    void copyCurrentSceneTo (int index);
    /** Session state: the scenes (with the current one captured). */
    juce::var scenesToVar();
    void scenesFromVar (const juce::var&, int current);
    /** A scene's name ("VERSE", "BREAKDOWN"...; empty = just its letter). Saved with the preset and the session. */
    juce::String getSceneName (int index) const;
    void setSceneName (int index, const juce::String& name);
    static constexpr int kMaxSceneName = 14;
    /** Factory scenes' level trims (dB on top of scene A's VOLUME), "Preset/B": tools/amplab/scene_trims.py. */
    static const std::map<juce::String, float>& sceneLevelTrims();
    /** The factory presets that have named scenes, with the names A..D. */
    std::vector<std::pair<juce::String, std::array<juce::String, kScenes>>> factoryPresetScenes() const;
    /** Tests: scene overrides of factory presets that are not scene parameters (typos, the chain order). */
    juce::StringArray factorySceneProblems() const;
    juce::var sceneNamesToVar() const;
    void sceneNamesFromVar (const juce::var&);

    static juce::File getPresetsDirectory();
    /** Tests: user presets, block presets and favourites go to this folder instead of the user's. */
    static void setPresetsDirectoryForTesting (const juce::File&);
    /** Moves presets of the first Swarmness versions (unreadable) out of the user bank; returns how many. */
    static int moveUnsupportedPresets (const juce::File& dir);
    /** User presets with a factory preset's name become "Name (user)". */
    void renameShadowedPresets();

    using ValueMap = std::map<juce::String, float>;

    /** Brings values saved by older versions up to date (also used for restored sessions). */
    static void migrateLegacyValues (ValueMap& values);

    /** Writes one of the ready-made TRAILS step patterns (HiveBlock::Fill) into a value map. */
    static void writeTrailFill (ValueMap& values, int fill);
    /** VOLUME per factory preset (dB), measured offline so the presets sit at a similar loudness. */
    static const std::map<juce::String, float>& presetLevelTrims();
    /** Writes a ready-made WINGS pattern (FlowGate::Fill) into values. */
    static void writeWingFill (ValueMap& values, int fill);
    /** One block's parameters (its sound, not its place in the chain), as text for the clipboard:
        "swarmness-block:NAME\nid=value\n..." - pasteBlock() applies it to the same kind of block. */
    juce::String copyBlock (int block) const;
    static bool clipboardHoldsBlock (const juce::String& text, int block);
    bool pasteBlock (int block, const juce::String& text);
    /** The parameter ids that belong to a block (the chain position and the stomps' wiring excluded). */
    juce::StringArray parameterIdsOf (int block) const;

    /** Block presets: a block's settings taken from any factory preset where it is on, or saved by the user. */
    juce::StringArray blockPresetSources (int block) const;            // factory presets with this block on
    bool applyBlockFromPreset (int block, const juce::String& presetName);
    juce::StringArray getUserBlockPresets (int block) const;
    bool saveUserBlockPreset (int block, const juce::String& name);
    bool loadUserBlockPreset (int block, const juce::String& name);
    bool deleteUserBlockPreset (int block, const juce::String& name);
    static juce::File blockPresetsDirectory (int block);

    /** Non-parameter data stored with user presets (the CRYPT impulse response path). */
    std::function<void (juce::DynamicObject&)> onSaveExtras;
    std::function<void (const juce::var&)> onLoadExtras;

private:

    void initialiseFactoryPresets();
    // FactoryLibrary.cpp: the modern metal / tricks / ambient presets, the categories' order, the scenes
    void addLibraryPresets();
    void organiseFactoryPresets();
    void defineFactoryScenes();
    void applyValues (const ValueMap& values, bool resetOthersToDefault);
    ValueMap captureValues() const;

    void takeSnapshot();
    void setCurrentName (const juce::String&);
    void stepPreset (bool userBank, int delta);

    juce::var toJson (const juce::String& name, const ValueMap& values) const;
    /** The whole preset as JSON: scene A as its parameters, the other scenes alongside. */
    juce::var presetJson (const juce::String& name);
    void loadScenesFromJson (const juce::var& json);
    static bool fromJson (const juce::var& json, juce::String& name, ValueMap& values);

    juce::AudioProcessorValueTreeState& apvts;
    struct FactoryPreset
    {
        juce::String name, category, description;
        ValueMap values;
        // scenes: names, and for B..D what differs from scene A ("+output" = dB on top of A's VOLUME)
        std::array<juce::String, kScenes> sceneNames {};
        std::array<ValueMap, kScenes> sceneOverrides {};
        bool library = false;   // from FactoryLibrary.cpp (listed early in their category)
    };
    /** Gives a factory preset its scenes: { name, overrides } for A..D (A's overrides are ignored). */
    void addFactoryScenes (const juce::String& preset, std::initializer_list<std::pair<juce::String, ValueMap>> scenesAtoD);
    void applyFactoryScenes (const FactoryPreset&);
    std::vector<FactoryPreset> factoryPresets;
    // Guarded by 'lock': the host may restore state from a non-message thread.
    mutable juce::CriticalSection lock;
    juce::String currentName { "Init" };
    std::map<juce::String, float> snapshot;   // normalised values at last load/save

    static bool isSceneParameter (const juce::String& id);
    ValueMap captureSceneValues() const;
    void resetScenes();
    void syncSceneSnapshot();
    std::array<ValueMap, kScenes> scenes;       // empty = not created yet
    std::array<ValueMap, kScenes> savedScenes;  // as loaded / saved (dirty tracking)
    std::array<juce::String, kScenes> sceneNames, savedSceneNames;
    int currentScene = 0;
};
