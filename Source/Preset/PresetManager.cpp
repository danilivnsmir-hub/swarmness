#include "PresetManager.h"
#include "../Version.h"
#include "../UndoHistory.h"
#include "../Parameters.h"
#include "../DSP/HiveBlock.h"
#include "../DSP/FlowGate.h"

const juce::String PresetManager::extension = ".swpreset";

namespace
{
    /** Footswitches and the footswitch mode are performance settings, not part of a sound. */
    bool isPresetParameter (const juce::String& id)
    {
        return ! isPerformanceParameter (id) && id != ParamIDs::switchMode;
    }

    constexpr int kMaxName = 64;
}

juce::String PresetManager::sanitiseName (const juce::String& name)
{
    return juce::File::createLegalFileName (name.trim()).substring (0, kMaxName).trim();
}

PresetManager::PresetManager (juce::AudioProcessorValueTreeState& state)
    : apvts (state)
{
    initialiseFactoryPresets();
    moveUnsupportedPresets (getPresetsDirectory());
    renameShadowedPresets();
    takeSnapshot();
}

int PresetManager::moveUnsupportedPresets (const juce::File& dir)
{
    // The first Swarmness versions (the old 1.x / 2.x numbering) wrote presets into the same folder (normalised values, no "plugin" tag).
    // They cannot be read any more: move them into a sub-folder instead of listing broken presets.
    int moved = 0;
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + extension))
    {
        const auto json = juce::JSON::parse (f);
        if (! json.isObject() || json["plugin"].toString() == "Swarmness")
            continue;   // (not an object: a file that cannot be read right now - locked, still in the cloud - stays)
        const auto oldDir = dir.getChildFile ("Old presets (unsupported)");
        oldDir.createDirectory();
        if (f.moveFileTo (oldDir.getNonexistentChildFile (f.getFileNameWithoutExtension(), extension, false)))
            ++moved;
    }
    return moved;
}

void PresetManager::renameShadowedPresets()
{
    // an update can bring a factory preset with the name of a user's own: the factory one would always win
    const auto dir = getPresetsDirectory();
    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + extension))
        if (const auto name = f.getFileNameWithoutExtension(); isFactoryPreset (name))
        {
            const bool starred = isFavourite (name);
            const auto renamed = dir.getNonexistentChildFile (name + " (user)", extension, false);
            if (f.moveFileTo (renamed) && starred)
                setFavourite (renamed.getFileNameWithoutExtension(), true);   // (which of the two was meant is not known: both keep the star)
        }
}

//==============================================================================
const std::map<juce::String, float>& PresetManager::presetLevelTrims()
{
    static const std::map<juce::String, float> trims {
        { "Arpeggio Repeats (FX)", -6.0f },
        { "Assembly Line", -4.5f },
        { "Broken Toy", -7.0f },
        { "Buzzsaw", -5.5f },
        { "Chapel Organ", 3.5f },
        { "Cocked Filter", -5.0f },
        { "Cold Tremolo", -8.0f },
        { "Dead Logic", 5.0f },
        { "Deep Below", -3.0f },
        { "Dotted Horizon (FX)", -2.0f },
        { "Drip Tank", -1.0f },
        { "Drip Tank (FX)", -4.0f },
        { "Endless Sustain", -4.0f },
        { "Frozen Lake", -1.0f },
        { "Frozen Lake (FX)", -5.0f },
        { "Glide Wall", -9.0f },
        { "Glide Wall (FX)", -14.5f },
        { "Groove Dive", -3.5f },
        { "Hard Rock Stack", -7.0f },
        { "Hive Collapse", -2.0f },
        { "Howling Hive", -5.5f },
        { "Jangle and Dirt", -4.5f },
        { "Jumbo Wall", -8.0f },
        { "Jumbo Wall (FX)", -10.0f },
        { "Kill Switch", -4.0f },
        { "Lamp Lit Blues", 2.5f },
        { "Laser Volley", -5.5f },
        { "Last Breakdown", -3.0f },
        { "Loop Garden", -1.0f },
        { "Math Room", -2.5f },
        { "Modern Rhythm", -1.0f },
        { "Octave Rip", -9.0f },
        { "Octave Rip (FX)", -20.0f },
        { "On the Edge", 1.0f },
        { "Piston", -9.5f },
        { "Pit Riff", -7.5f },
        { "Procession", -6.5f },
        { "Rust Bucket", -7.5f },
        { "Rust Bucket (FX)", -16.0f },
        { "Self Playing", -4.0f },
        { "Self Playing (FX)", -16.5f },
        { "Slow Bloom", 4.0f },
        { "Slow Bloom (FX)", -2.5f },
        { "Spinning Room", -5.5f },
        { "Static Wall", -6.5f },
        { "Stutter Edit", -3.5f },
        { "Synth Machine", -9.0f },
        { "Tar Pit", -4.5f },
        { "Torn Speaker", -6.0f },
        { "Twin Guitars", -4.5f },
        { "Two Amp Wall", -5.5f },
        { "Velcro Riff", -7.0f },
        { "Worn Cassette", -2.5f },
    };
    return trims;
}

juce::StringArray PresetManager::getFactoryPresetNames() const
{
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        names.add (fp.name);
    return names;
}

juce::StringArray PresetManager::getFactoryCategories() const
{
    juce::StringArray cats;
    for (const auto& fp : factoryPresets)
        cats.addIfNotAlreadyThere (fp.category);
    return cats;
}

juce::StringArray PresetManager::getFactoryPresetNames (const juce::String& category) const
{
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        if (fp.category == category)
            names.add (fp.name);
    // "Start here": after Init, a tour of the library - one finished sound per direction. They stay in their own
    // categories too (like FAVOURITES, a second place to find them); the bank's order and the arrows are unchanged.
    if (category == "Start here")
        for (const char* n : { "Modern Rhythm", "Hard Rock Stack", "Wide Clean", "Endless Sustain", "Rust Bucket", "Glide Wall",
                               "Dotted Horizon", "Self Playing", "Howling Hive", "Loop Garden" })
            if (isFactoryPreset (n))
                names.add (n);
    return names;
}

namespace
{
    juce::File favouritesFile() { return PresetManager::getPresetsDirectory().getChildFile ("favourites.txt"); }
}

juce::StringArray PresetManager::getFavourites() const
{
    juce::StringArray names;
    names.addLines (favouritesFile().loadFileAsString());
    names.trim();
    names.removeEmptyStrings();
    names.removeDuplicates (false);
    // only presets that still exist
    juce::StringArray out;
    for (const auto& n : names)
        if (isFactoryPreset (n) || isUserPreset (n))
            out.add (n);
    return out;
}

bool PresetManager::isFavourite (const juce::String& name) const
{
    return getFavourites().contains (name);
}

void PresetManager::setFavourite (const juce::String& name, bool favourite)
{
    auto names = getFavourites();
    if (favourite) names.addIfNotAlreadyThere (name);
    else           names.removeString (name);
    getPresetsDirectory().createDirectory();
    favouritesFile().replaceWithText (names.joinIntoString ("\n") + "\n");
}

juce::String PresetManager::getPresetDescription (const juce::String& name) const
{
    for (const auto& fp : factoryPresets)
        if (fp.name == name)
            return fp.description;
    return {};
}

juce::StringArray PresetManager::getUserPresetNames() const
{
    juce::StringArray names;
    for (const auto& f : getPresetsDirectory().findChildFiles (juce::File::findFiles, false, "*" + extension))
        names.add (f.getFileNameWithoutExtension());
    names.sortNatural();
    return names;
}

juce::StringArray PresetManager::getAllPresetNames() const
{
    auto names = getFactoryPresetNames();
    for (const auto& n : getUserPresetNames())
        if (! names.contains (n))
            names.add (n);
    return names;
}

bool PresetManager::isFactoryPreset (const juce::String& name) const
{
    return getFactoryPresetNames().contains (name);
}

bool PresetManager::isUserPreset (const juce::String& name) const
{
    return ! isFactoryPreset (name) && getPresetsDirectory().getChildFile (name + extension).existsAsFile();
}

namespace { juce::File& presetsDirectoryOverride() { static juce::File f; return f; } }

void PresetManager::setPresetsDirectoryForTesting (const juce::File& dir) { presetsDirectoryOverride() = dir; }

juce::File PresetManager::getPresetsDirectory()
{
    if (presetsDirectoryOverride() != juce::File())
        return presetsDirectoryOverride();
   #if JUCE_MAC
    auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Presets/Swarmness");
   #elif JUCE_WINDOWS
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Swarmness/Presets");
   #else
    auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile (".swarmness/presets");
   #endif

    if (! dir.isDirectory())
        dir.createDirectory();
    return dir;
}

//==============================================================================
PresetManager::ValueMap PresetManager::captureValues() const
{
    ValueMap values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isPresetParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->convertFrom0to1 (ranged->getValue());
    return values;
}

void PresetManager::applyValues (const ValueMap& values, bool resetOthersToDefault)
{
    for (auto* param : apvts.processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param);
        if (ranged == nullptr || ! isPresetParameter (ranged->getParameterID()))
            continue;

        float normalised = -1.0f;
        if (auto it = values.find (ranged->getParameterID()); it != values.end())
            normalised = ranged->convertTo0to1 (it->second);
        else if (resetOthersToDefault)
            normalised = ranged->getDefaultValue();

        if (normalised >= 0.0f)   // (false for a NaN in a damaged file)
        {
            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, normalised));
            ranged->endChangeGesture();
        }
    }
}

juce::StringArray PresetManager::parameterIdsOf (int block) const
{
    // groups of the layout -> blocks (the appended groups go to their blocks too; "tricks" holds one knob of each)
    static const std::map<juce::String, int> groups {
        { "shift", Chain::shift }, { "hive", Chain::pitch }, { "hiveStop", Chain::pitch }, { "swarm", Chain::swarm }, { "fuzz", Chain::smoke },
        { "flow", Chain::wings }, { "wingsSteps", Chain::wings }, { "comb", Chain::comb }, { "carve", Chain::carve }, { "crypt", Chain::crypt },
        { "cryptFreeze", Chain::crypt }, { "amp", Chain::amp }, { "wasp", Chain::drive }, { "waspCharacter", Chain::drive }, { "cab", Chain::cab },
        { "honey", Chain::honey }, { "cryptSpace", Chain::crypt }, { "haunt", Chain::haunt }, { "swarmEngine", Chain::swarm }, { "wingsEngine", Chain::wings },
        { "cabMore", Chain::cab },
        { "rigMix", Chain::amp }, { "ampB", Chain::amp }, { "cabB", Chain::cab }, { "ampChannels", Chain::amp }, { "carveMore", Chain::carve },
        { "cryptTails", Chain::crypt }, { "hauntTails", Chain::haunt }, { "shiftSync", Chain::shift }, { "shiftGrit", Chain::shift }, { "trailsNotes", Chain::pitch }, { "hiveScale", Chain::pitch }, { "hiveGrit", Chain::pitch }, { "hiveMore", Chain::pitch } };
    juce::StringArray ids;
    std::function<void (const juce::AudioProcessorParameterGroup&, int)> walk = [&] (const juce::AudioProcessorParameterGroup& g, int owner)
    {
        for (auto* node : g)
        {
            if (auto* sub = node->getGroup())
            {
                auto it = groups.find (sub->getID());
                walk (*sub, it != groups.end() ? it->second : -1);
            }
            else if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (node->getParameter()))
            {
                const auto id = ranged->getParameterID();
                int mine = owner;
                if (id == ParamIDs::fuzzCrush) mine = Chain::smoke;
                if (id == ParamIDs::swarmRing) mine = Chain::swarm;
                if (mine == block && isPresetParameter (id) && ! id.startsWith ("chain") && ! id.startsWith ("lane"))
                    ids.add (id);
            }
        }
    };
    walk (apvts.processor.getParameterTree(), -1);
    return ids;
}

juce::String PresetManager::copyBlock (int block) const
{
    juce::String text = "swarmness-block:" + juce::String (Chain::names[block]) + "\n";
    for (const auto& id : parameterIdsOf (block))
        if (auto* p = apvts.getParameter (id))
            text << id << "=" << juce::String (p->convertFrom0to1 (p->getValue()), 4) << "\n";
    return text;
}

bool PresetManager::clipboardHoldsBlock (const juce::String& text, int block)
{
    const auto header = text.upToFirstOccurrenceOf ("\n", false, false).trimEnd();   // CR / LF either way
    return header == "swarmness-block:" + juce::String (Chain::names[block]);
}

bool PresetManager::pasteBlock (int block, const juce::String& text)
{
    if (! clipboardHoldsBlock (text, block))
        return false;
    const auto allowed = parameterIdsOf (block);
    ValueMap values;
    for (const auto& line : juce::StringArray::fromLines (text))
    {
        const auto id = line.upToFirstOccurrenceOf ("=", false, false).trim();
        if (line.contains ("=") && allowed.contains (id))
            values[id] = line.fromFirstOccurrenceOf ("=", false, false).getFloatValue();
    }
    // a block saved by an older version: its values as this one reads them, and only this block's
    migrateLegacyValues (values);
    for (auto it = values.begin(); it != values.end();)
        it = allowed.contains (it->first) ? std::next (it) : values.erase (it);
    const UndoHistory::Transaction step (undo, juce::String ("PASTE ") + Chain::names[block]);
    applyValues (values, false);
    return ! values.empty();
}

juce::StringArray PresetManager::blockPresetSources (int block) const
{
    const char* powerId = nullptr;
    switch (block)
    {
        case Chain::pitch: powerId = ParamIDs::rbOn; break;   case Chain::smoke: powerId = ParamIDs::fuzzOn; break;
        case Chain::swarm: powerId = ParamIDs::swarmOn; break; case Chain::wings: powerId = ParamIDs::flowOn; break;
        case Chain::comb:  powerId = ParamIDs::geqOn; break;   case Chain::carve: powerId = ParamIDs::peqOn; break;
        case Chain::crypt: powerId = ParamIDs::revOn; break;   case Chain::shift: powerId = ParamIDs::shOn; break;
        case Chain::amp:   powerId = ParamIDs::ampOn; break;   case Chain::cab:   powerId = ParamIDs::cabOn; break;
        case Chain::drive: powerId = ParamIDs::drvOn; break;   case Chain::honey: powerId = ParamIDs::hnOn; break;
        case Chain::haunt: powerId = ParamIDs::dlOn; break;
        default: return {};
    }
    juce::StringArray names;
    for (const auto& fp : factoryPresets)
        if (! fp.name.endsWith (" (FX)"))
            if (auto it = fp.values.find (powerId); it != fp.values.end() && it->second > 0.5f)
                names.add (fp.name);
    return names;
}

bool PresetManager::applyBlockFromPreset (int block, const juce::String& presetName)
{
    const UndoHistory::Transaction step (undo, juce::String (Chain::names[juce::jlimit (0, Chain::numBlocks - 1, block)]) + " FROM " + presetName);
    for (const auto& fp : factoryPresets)
        if (fp.name == presetName)
        {
            // the preset's values for this block, defaults for what it does not set
            ValueMap values;
            for (const auto& id : parameterIdsOf (block))
                if (auto* p = apvts.getParameter (id))
                {
                    auto it = fp.values.find (id);
                    values[id] = it != fp.values.end() ? it->second : p->convertFrom0to1 (p->getDefaultValue());
                }
            applyValues (values, false);
            return true;
        }
    return false;
}

juce::File PresetManager::blockPresetsDirectory (int block)
{
    return getPresetsDirectory().getChildFile ("Blocks").getChildFile (Chain::names[juce::jlimit (0, Chain::numBlocks - 1, block)]);
}

juce::StringArray PresetManager::getUserBlockPresets (int block) const
{
    juce::StringArray names;
    for (const auto& f : blockPresetsDirectory (block).findChildFiles (juce::File::findFiles, false, "*.swarmblock"))
        names.add (f.getFileNameWithoutExtension());
    names.sort (true);
    return names;
}

bool PresetManager::saveUserBlockPreset (int block, const juce::String& name)
{
    const auto clean = sanitiseName (name);
    if (clean.isEmpty())
        return false;
    auto dir = blockPresetsDirectory (block);
    dir.createDirectory();
    return dir.getChildFile (clean + ".swarmblock").replaceWithText (copyBlock (block), false, false, "\n");
}

bool PresetManager::loadUserBlockPreset (int block, const juce::String& name)
{
    const auto f = blockPresetsDirectory (block).getChildFile (name + ".swarmblock");
    return f.existsAsFile() && pasteBlock (block, f.loadFileAsString());
}

bool PresetManager::deleteUserBlockPreset (int block, const juce::String& name)
{
    return blockPresetsDirectory (block).getChildFile (name + ".swarmblock").deleteFile();
}

void PresetManager::takeSnapshot()
{
    std::map<juce::String, float> values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isPresetParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->getValue();

    const juce::ScopedLock sl (lock);
    snapshot = std::move (values);
    savedScenes = scenes;
    if (! scenes[(size_t) currentScene].empty())
        savedScenes[(size_t) currentScene] = captureSceneValues();
}

juce::String PresetManager::getCurrentPresetName() const
{
    const juce::ScopedLock sl (lock);
    return currentName;
}

void PresetManager::setCurrentName (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    currentName = name;
}

bool PresetManager::isDirty() const
{
    const juce::ScopedLock sl (lock);
    for (int k = 0; k < kScenes; ++k)
        if (k != currentScene && scenes[(size_t) k] != savedScenes[(size_t) k])
            return true;
    if (sceneNames != savedSceneNames)
        return true;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (auto it = snapshot.find (ranged->getParameterID()); it != snapshot.end())
                if (std::abs (it->second - ranged->getValue()) > 1.0e-4f)
                    return true;
    return false;
}

void PresetManager::restoreFromState (const juce::String& presetName)
{
    setCurrentName (presetName.isNotEmpty() ? presetName : juce::String ("Init"));
    takeSnapshot();
}

//==============================================================================
juce::var PresetManager::toJson (const juce::String& name, const ValueMap& values) const
{
    auto* root = new juce::DynamicObject();
    root->setProperty ("name", name);
    root->setProperty ("plugin", "Swarmness");
    root->setProperty ("version", SWARMNESS_VERSION_LABEL);

    auto* params = new juce::DynamicObject();
    for (const auto& [id, value] : values)
        params->setProperty (id, value);
    root->setProperty ("parameters", juce::var (params));
    if (onSaveExtras)
        onSaveExtras (*root);

    return juce::var (root);
}

bool PresetManager::fromJson (const juce::var& json, juce::String& name, ValueMap& values)
{
    auto* params = json["parameters"].getDynamicObject();
    if (params == nullptr)
        return false;

    name = json["name"].toString();
    for (const auto& prop : params->getProperties())
        if (prop.value.isDouble() || prop.value.isInt() || prop.value.isInt64() || prop.value.isBool())
            values[prop.name.toString()] = (float) (double) prop.value;
    migrateLegacyValues (values);
    return true;
}

void PresetManager::writeTrailFill (ValueMap& values, int fill)
{
    const auto pattern = HiveBlock::makeFill (fill);
    values[ParamIDs::trSteps] = (float) pattern.numSteps;
    for (size_t k = 0; k < (size_t) HiveBlock::kMaxSteps; ++k)
    {
        values[ParamIDs::trLevels[k]] = 100.0f * pattern.level[k];
        values[ParamIDs::trMoves[k]] = (float) pattern.move[k];
    }
}

void PresetManager::writeWingFill (ValueMap& values, int fill)
{
    const auto pattern = FlowGate::makeFill (fill);
    values[ParamIDs::wgSteps] = (float) pattern.numSteps;
    bool actions = false;
    for (size_t k = 0; k < (size_t) FlowGate::kMaxSteps; ++k)
    {
        values[ParamIDs::wgLevels[k]] = 100.0f * pattern.level[k];
        values[ParamIDs::wgActions[k]] = (float) pattern.move[k];
        actions = actions || pattern.move[k] != FlowGate::actPlay;
    }
    if (actions)
        values[ParamIDs::wgMode] = (float) FlowGate::stutter;   // the actions only play in STUTTER
}

void PresetManager::migrateLegacyValues (ValueMap& values)
{
    using namespace ParamIDs;
    auto has = [&values] (const char* id) { return values.find (id) != values.end(); };
    auto get = [&values] (const char* id, float def) { auto it = values.find (id); return it != values.end() ? it->second : def; };

    // 1.4.1: HAUNT's LO-FI is gone - an old LO-FI setting opens on TAPE
    if (auto it = values.find (dlMode); it != values.end() && juce::roundToInt (it->second) == 3)
        it->second = 1.0f;

    // 1.4: CRUNCH and LEAD got their own knobs. Before, one set served every channel: copy it to them
    for (int rig = 0; rig < 2; ++rig)
    {
        const auto& clean = ampKnobsFor (rig, 0);
        const char* const from[] { clean.gain, clean.bass, clean.mid, clean.treble, clean.presence, clean.depth, clean.master };
        for (int ch = 1; ch <= 2; ++ch)
        {
            const auto& own = ampKnobsFor (rig, ch);
            const char* const to[] { own.gain, own.bass, own.mid, own.treble, own.presence, own.depth, own.master };
            for (int k = 0; k < 7; ++k)
                if (has (from[k]) && ! has (to[k]))
                    values[to[k]] = values[from[k]];
        }
    }

    // Beta.19 and older: STING had DIVE and its own RAW / DETUNE
    const bool fromSting = ! has (shiftA) && ! has (shiftB);
    if (fromSting && get (noiseDownLegacy, 0.0f) > 0.5f)
    {
        values[shiftA] = -12.0f;
        values[shiftB] = -24.0f;
    }

    // Beta.25: SHIFT split off HIVE again, each with its own MANGLE / RAW / DETUNE / SNAP.
    // Beta.20-24 shared one set, so both blocks get a copy; STING values (beta.19) go to SHIFT.
    if (! has (shRaw))
    {
        if (fromSting && (has (stingRawLegacy) || has (stingDetuneLegacy)))
        {
            values[shRaw] = get (stingRawLegacy, 1.0f);
            values[shDetune] = get (stingDetuneLegacy, 0.0f);
        }
        else
        {
            values[shRaw] = get (rbRaw, 1.0f);
            values[shDetune] = get (rbDetune, 0.0f);
            values[hvAngerLegacy] = get (panic, 0.0f);
            values[hvFrenzyLegacy] = get (chaos, 0.0f);
            values[hvBuzzLegacy] = get (speed, 0.0f);
        }
        values[shSnap] = get (rbSnap, 1.0f);
    }
    // SHIFT goes where HIVE was (same slot: SHIFT sorts first), on the same lane
    if (! has (Chain::slotIds[Chain::shift]))
    {
        values[Chain::slotIds[Chain::shift]] = get (Chain::slotIds[Chain::pitch], (float) Chain::defaultSlots[Chain::pitch]);
        values[Chain::laneIds[Chain::shift]] = get (Chain::laneIds[Chain::pitch], 0.0f);
    }
    values.erase (hiveFollowLegacy);

    // v3.1: AMP and CAB join the chain right after HIVE (on the main line)
    if (! has (Chain::slotIds[Chain::amp]) && has (Chain::slotIds[Chain::pitch]))
    {
        const float hiveSlot = get (Chain::slotIds[Chain::pitch], (float) Chain::defaultSlots[Chain::pitch]);
        values[Chain::slotIds[Chain::amp]] = juce::jmin ((float) Chain::slotMax, hiveSlot + 3.0f);
        values[Chain::slotIds[Chain::cab]] = juce::jmin ((float) Chain::slotMax, hiveSlot + 6.0f);
    }

    // v3.1: WASP (overdrive) joins right in front of the AMP (same slot: WASP sorts first), same lane
    if (! has (Chain::slotIds[Chain::drive]) && has (Chain::slotIds[Chain::amp]))
    {
        values[Chain::slotIds[Chain::drive]] = get (Chain::slotIds[Chain::amp], (float) Chain::defaultSlots[Chain::amp]);
        values[Chain::laneIds[Chain::drive]] = get (Chain::laneIds[Chain::amp], 0.0f);
    }

    // Beta.25-27: HIVE's ANGER / FRENZY / BUZZ -> the single MANGLE knob
    if (has (hvAngerLegacy) || has (hvFrenzyLegacy) || has (hvBuzzLegacy))
    {
        if (! has (hvMangle))
            values[hvMangle] = 100.0f * HiveBlock::mangleFromParts (get (hvAngerLegacy, 0.0f) * 0.01f, get (hvFrenzyLegacy, 0.0f) * 0.01f,
                                                                   get (hvBuzzLegacy, 0.0f) * 0.01f);
        values.erase (hvAngerLegacy);
        values.erase (hvFrenzyLegacy);
        values.erase (hvBuzzLegacy);
    }

    // GATE turned the right way round: 0 = full repeats, more = shorter chops
    if (auto it = values.find (trGateLegacy); it != values.end())
    {
        if (! has (trChop))
            values[trChop] = juce::jlimit (0.0f, 100.0f, (100.0f - it->second) / 0.95f);
        values.erase (it);
    }
    values.erase (noiseDownLegacy);
    values.erase (stingRawLegacy);
    values.erase (stingDetuneLegacy);

    // Beta.20-22: one PATTERN choice -> the same pattern as TRAILS steps
    if (auto it = values.find (hivePatternLegacy); it != values.end())
    {
        const int fill = juce::jlimit (0, (int) HiveBlock::numFills - 1, juce::roundToInt (it->second));
        values.erase (it);
        if (! has (trMoves[0]))
            writeTrailFill (values, fill);
    }

    // 1.3: HAUNT (the delay) joins right in front of CRYPT (same slot: HAUNT sorts first), same lane
    if (! has (Chain::slotIds[Chain::haunt]) && has (Chain::slotIds[Chain::crypt]))
    {
        values[Chain::slotIds[Chain::haunt]] = get (Chain::slotIds[Chain::crypt], (float) Chain::defaultSlots[Chain::crypt]);
        values[Chain::laneIds[Chain::haunt]] = get (Chain::laneIds[Chain::crypt], 0.0f);
    }

    // Before the reorderable chain, SMOKE had a PRE / POST switch.
    if (auto it = values.find (ParamIDs::fuzzPostLegacy); it != values.end())
    {
        if (it->second > 0.5f && values.find (Chain::slotIds[Chain::smoke]) == values.end())
            values[Chain::slotIds[Chain::smoke]] = (float) Chain::legacyPostSmokeSlot;
        values.erase (it);
    }
}

bool PresetManager::loadPreset (const juce::String& name)
{
    const UndoHistory::Transaction step (undo, "LOAD " + name, true);
    for (const auto& fp : factoryPresets)
    {
        if (fp.name == name)
        {
            applyValues (fp.values, true);
            loadScenesFromJson ({});
            applyFactoryScenes (fp);
            setCurrentName (name);
            takeSnapshot();
            return true;
        }
    }

    auto file = getPresetsDirectory().getChildFile (name + extension);
    if (! file.existsAsFile())
        return false;

    juce::String storedName;
    ValueMap values;
    const auto json = juce::JSON::parse (file);
    if (! fromJson (json, storedName, values))
        return false;

    applyValues (values, true);
    loadScenesFromJson (json);
    if (onLoadExtras)
        onLoadExtras (json);
    setCurrentName (name);
    takeSnapshot();
    return true;
}

void PresetManager::loadNextPreset (bool userBank)     { stepPreset (userBank, 1); }
void PresetManager::loadPreviousPreset (bool userBank) { stepPreset (userBank, -1); }

void PresetManager::stepPreset (bool userBank, int delta)
{
    const auto names = userBank ? getUserPresetNames() : getFactoryPresetNames();
    if (names.isEmpty()) return;
    const int idx = names.indexOf (getCurrentPresetName());
    const int n = names.size();
    const int next = idx < 0 ? (delta > 0 ? 0 : n - 1) : ((idx + delta) % n + n) % n;
    loadPreset (names[next]);
}

bool PresetManager::saveUserPreset (const juce::String& rawName)
{
    const auto name = sanitiseName (rawName);
    if (name.isEmpty() || isFactoryPreset (name))
        return false;

    auto file = getPresetsDirectory().getChildFile (name + extension);
    if (! file.replaceWithText (juce::JSON::toString (presetJson (name))))
        return false;

    setCurrentName (name);
    takeSnapshot();
    return true;
}

bool PresetManager::deleteUserPreset (const juce::String& name)
{
    if (! isUserPreset (name))
        return false;

    const int idx = getUserPresetNames().indexOf (name);

    if (! getPresetsDirectory().getChildFile (name + extension).deleteFile())
        return false;

    // Stay in the user bank if possible: move to the neighbouring user preset, else back to Init.
    if (getCurrentPresetName() == name)
    {
        const auto remaining = getUserPresetNames();
        loadPreset (remaining.isEmpty() ? juce::String ("Init")
                                        : remaining[juce::jlimit (0, remaining.size() - 1, idx - 1)]);
    }
    return true;
}

bool PresetManager::importPreset (const juce::File& file)
{
    juce::String name;
    ValueMap values;
    const auto json = juce::JSON::parse (file);
    if (! fromJson (json, name, values))
        return false;

    if (name.isEmpty())
        name = file.getFileNameWithoutExtension();
    name = sanitiseName (name);
    // never over an existing user preset: "Name (2)", "Name (3)"... (a long name makes room for the suffix)
    const auto base = name;
    auto with = [&base] (const juce::String& suffix) { return base.substring (0, kMaxName - suffix.length()).trimEnd() + suffix; };
    if (isFactoryPreset (name))
        name = with (" (imported)");
    for (int k = 2; isUserPreset (name) || isFactoryPreset (name); ++k)
        name = with (" (" + juce::String (k) + ")");

    applyValues (values, true);
    loadScenesFromJson (json);
    if (onLoadExtras)
        onLoadExtras (json);
    return saveUserPreset (name);
}

bool PresetManager::exportPreset (const juce::File& file)
{
    return file.replaceWithText (juce::JSON::toString (presetJson (file.getFileNameWithoutExtension())));
}

//==============================================================================
bool PresetManager::isSceneParameter (const juce::String& id)
{
    if (! isPresetParameter (id))
        return false;
    for (int b = 0; b < Chain::numBlocks; ++b)
        if (id == Chain::slotIds[b] || id == Chain::laneIds[b])
            return false;   // the chain order / routing is shared by all scenes
    return true;
}

PresetManager::ValueMap PresetManager::captureSceneValues() const
{
    ValueMap values;
    for (auto* param : apvts.processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (param))
            if (isSceneParameter (ranged->getParameterID()))
                values[ranged->getParameterID()] = ranged->convertFrom0to1 (ranged->getValue());
    return values;
}

void PresetManager::resetScenes()
{
    {
        const juce::ScopedLock sl (lock);
        for (auto& sc : scenes) sc.clear();
        for (auto& sc : savedScenes) sc.clear();
        for (auto& n : sceneNames) n.clear();
        savedSceneNames = sceneNames;
        currentScene = 0;
    }
    if (auto* p = apvts.getParameter (ParamIDs::scene))
        p->setValueNotifyingHost (0.0f);
}

void PresetManager::loadScenesFromJson (const juce::var& json)
{
    resetScenes();
    const juce::ScopedLock sl (lock);
    scenes[0] = captureSceneValues();
    if (auto* list = json["scenes"].getArray())
        for (int k = 1; k < juce::jmin (kScenes, list->size()); ++k)
            if (auto* obj = (*list)[k].getDynamicObject())
            {
                ValueMap values;
                for (const auto& prop : obj->getProperties())
                    if (const float v = (float) (double) prop.value; std::isfinite (v))
                        values[prop.name.toString()] = v;
                if (values.empty())
                    continue;
                migrateLegacyValues (values);
                // a scene only holds scene parameters; anything missing comes from scene A
                ValueMap full = scenes[0];
                for (const auto& [id, v] : values)
                    if (full.find (id) != full.end())
                        full[id] = v;
                scenes[(size_t) k] = std::move (full);
            }
    savedScenes = scenes;
    if (auto* names = json["sceneNames"].getArray())
        for (int k = 0; k < juce::jmin (kScenes, names->size()); ++k)
            sceneNames[(size_t) k] = (*names)[k].toString().substring (0, kMaxSceneName);
    savedSceneNames = sceneNames;
}

juce::var PresetManager::presetJson (const juce::String& name)
{
    const juce::ScopedLock sl (lock);
    scenes[(size_t) currentScene] = captureSceneValues();
    auto values = captureValues();
    for (const auto& [id, v] : scenes[0])
        values[id] = v;   // the preset's own parameters = scene A
    auto json = toJson (name, values);
    bool any = false;
    juce::Array<juce::var> list;
    for (int k = 0; k < kScenes; ++k)
    {
        auto* obj = new juce::DynamicObject();
        if (k > 0 && ! scenes[(size_t) k].empty())
        {
            any = true;
            for (const auto& [id, v] : scenes[(size_t) k])
                obj->setProperty (id, v);
        }
        list.add (juce::var (obj));
    }
    if (any)
        json.getDynamicObject()->setProperty ("scenes", list);
    bool named = false;
    for (const auto& n : sceneNames)
        named = named || n.isNotEmpty();
    if (named)
        json.getDynamicObject()->setProperty ("sceneNames", sceneNamesToVar());
    return json;
}

juce::String PresetManager::getSceneName (int index) const
{
    const juce::ScopedLock sl (lock);
    return sceneNames[(size_t) juce::jlimit (0, kScenes - 1, index)];
}

void PresetManager::setSceneName (int index, const juce::String& name)
{
    const UndoHistory::Transaction step (undo, "RENAME SCENE");
    const juce::ScopedLock sl (lock);
    sceneNames[(size_t) juce::jlimit (0, kScenes - 1, index)] = name.trim().toUpperCase().substring (0, kMaxSceneName);
}

juce::var PresetManager::sceneNamesToVar() const
{
    const juce::ScopedLock sl (lock);
    juce::Array<juce::var> list;
    for (const auto& n : sceneNames)
        list.add (n);
    return list;
}

void PresetManager::sceneNamesFromVar (const juce::var& v)
{
    const juce::ScopedLock sl (lock);
    for (auto& n : sceneNames) n.clear();
    if (auto* list = v.getArray())
        for (int k = 0; k < juce::jmin (kScenes, list->size()); ++k)
            sceneNames[(size_t) k] = (*list)[k].toString().substring (0, kMaxSceneName);
    savedSceneNames = sceneNames;
}

std::vector<std::pair<juce::String, std::array<juce::String, PresetManager::kScenes>>> PresetManager::factoryPresetScenes() const
{
    std::vector<std::pair<juce::String, std::array<juce::String, kScenes>>> list;
    for (const auto& fp : factoryPresets)
        if (fp.sceneNames[0].isNotEmpty())
            list.push_back ({ fp.name, fp.sceneNames });
    return list;
}

const std::map<juce::String, float>& PresetManager::sceneLevelTrims()
{
    // measured on a real DI by integrated loudness: LEAD / SOLO scenes 2 LU over scene A, the others level with it
    static const std::map<juce::String, float> trims {
        { "Assembly Line/B", 1.5f },
        { "Assembly Line/C", -3.5f },
        { "Assembly Line/D", -1.5f },
        { "Barber Pole/C", -1.5f },
        { "Broken Toy/C", 4.5f },
        { "Buzzsaw/B", 1.0f },
        { "Buzzsaw/D", 1.0f },
        { "Chapel Organ/B", -2.5f },
        { "Chapel Organ/C", -6.0f },
        { "Chapel Organ/D", -3.0f },
        { "Cocked Filter/C", -2.0f },
        { "Cocked Filter/D", -2.0f },
        { "Cold Tremolo/B", 1.5f },
        { "Cold Tremolo/D", -1.5f },
        { "Dead Logic/C", -1.0f },
        { "Dead Logic/D", -1.5f },
        { "Deep Below/C", 1.5f },
        { "Deep Below/D", -1.0f },
        { "Dotted Horizon (FX)/B", -14.0f },
        { "Dotted Horizon (FX)/C", -14.5f },
        { "Dotted Horizon (FX)/D", -4.0f },
        { "Dotted Horizon/B", -1.0f },
        { "Dotted Horizon/C", -5.5f },
        { "Dotted Horizon/D", 4.5f },
        { "Drip Tank (FX)/B", 1.0f },
        { "Drip Tank (FX)/D", -14.0f },
        { "Drip Tank/C", -3.5f },
        { "Drip Tank/D", -3.5f },
        { "Endless Sustain/B", -2.0f },
        { "Endless Sustain/C", -2.0f },
        { "Frozen Lake (FX)/C", 1.0f },
        { "Frozen Lake (FX)/D", 4.5f },
        { "Frozen Lake/B", -1.0f },
        { "Frozen Lake/C", 3.0f },
        { "Frozen Lake/D", 3.0f },
        { "Glide Wall (FX)/B", 6.0f },
        { "Glide Wall (FX)/C", -2.0f },
        { "Glide Wall (FX)/D", -4.5f },
        { "Glide Wall/B", 2.5f },
        { "Glide Wall/C", -1.0f },
        { "Glide Wall/D", -2.5f },
        { "Groove Dive/B", 1.0f },
        { "Groove Dive/D", 1.0f },
        { "Hard Rock Stack/C", 1.5f },
        { "Hive Collapse/D", 5.5f },
        { "Howling Hive/D", 2.0f },
        { "Jangle and Dirt/B", -2.5f },
        { "Jangle and Dirt/D", -2.5f },
        { "Jumbo Wall (FX)/B", 4.0f },
        { "Jumbo Wall (FX)/C", -3.5f },
        { "Jumbo Wall (FX)/D", -4.5f },
        { "Jumbo Wall/B", 4.5f },
        { "Jumbo Wall/C", 2.5f },
        { "Jumbo Wall/D", -4.5f },
        { "Lamp Lit Blues/C", 1.5f },
        { "Laser Volley/C", -1.0f },
        { "Laser Volley/D", 1.0f },
        { "Last Breakdown/C", -1.0f },
        { "Last Breakdown/D", -2.5f },
        { "Lonely Tower/D", 1.0f },
        { "Loop Garden/B", 5.5f },
        { "Loop Garden/C", -5.0f },
        { "Loop Garden/D", -1.0f },
        { "Math Room/B", 1.0f },
        { "Math Room/C", -1.5f },
        { "Modern Rhythm/B", 1.0f },
        { "Modern Rhythm/D", -1.0f },
        { "Octave Rip (FX)/B", -3.5f },
        { "Octave Rip (FX)/C", 5.5f },
        { "Octave Rip (FX)/D", 5.0f },
        { "Octave Rip/B", 6.0f },
        { "Octave Rip/C", 1.5f },
        { "Octave Rip/D", 1.5f },
        { "On the Edge/B", -7.0f },
        { "On the Edge/C", 2.0f },
        { "On the Edge/D", 2.0f },
        { "Piston/B", 2.5f },
        { "Piston/C", 1.5f },
        { "Piston/D", 5.5f },
        { "Pit Riff/C", -1.0f },
        { "Procession/C", 1.0f },
        { "Procession/D", 2.0f },
        { "Rust Bucket (FX)/B", 1.0f },
        { "Rust Bucket (FX)/C", 1.5f },
        { "Rust Bucket (FX)/D", 1.5f },
        { "Rust Bucket/C", 1.0f },
        { "Self Playing (FX)/D", 10.5f },
        { "Slow Bloom (FX)/B", 4.5f },
        { "Slow Bloom (FX)/C", -3.5f },
        { "Slow Bloom (FX)/D", -15.0f },
        { "Slow Bloom/B", 4.5f },
        { "Slow Bloom/C", -2.5f },
        { "Slow Bloom/D", -5.5f },
        { "Snap Funk/B", -2.0f },
        { "Snap Funk/D", -3.0f },
        { "Spinning Room/C", 1.5f },
        { "Spinning Room/D", 1.0f },
        { "Static Wall/C", -3.0f },
        { "Synth Machine/B", 2.0f },
        { "Synth Machine/C", 4.5f },
        { "Synth Machine/D", 1.0f },
        { "Tar Pit/B", -1.0f },
        { "Tar Pit/C", 1.5f },
        { "Tar Pit/D", 1.5f },
        { "Torn Speaker/B", 2.0f },
        { "Torn Speaker/C", -2.0f },
        { "Torn Speaker/D", 2.0f },
        { "Twang Slap/B", 3.0f },
        { "Twang Slap/C", -3.5f },
        { "Twang Slap/D", -1.0f },
        { "Two Amp Wall/B", 1.5f },
        { "Two Amp Wall/C", 1.5f },
        { "Two Amp Wall/D", 2.5f },
        { "Velcro Riff/D", 1.5f },
        { "Wide Clean/B", -1.5f },
        { "Wide Clean/D", 1.5f },
        { "Worn Cassette/C", -1.0f },
        { "Worn Cassette/D", -5.5f },
    };
    return trims;
}

juce::StringArray PresetManager::factorySceneProblems() const
{
    juce::StringArray problems;
    for (const auto& fp : factoryPresets)
        for (int k = 1; k < kScenes; ++k)
        {
            for (const auto& [id, v] : fp.sceneOverrides[(size_t) k])
                if (id != "+output" && (! isSceneParameter (id) || apvts.getParameter (id) == nullptr))
                    problems.add (fp.name + " / " + juce::String::charToString ((juce::juce_wchar) ('A' + k)) + ": " + id);
            if (! fp.sceneOverrides[(size_t) k].empty() && fp.sceneNames[(size_t) k].isEmpty())
                problems.add (fp.name + ": scene " + juce::String::charToString ((juce::juce_wchar) ('A' + k)) + " has no name");
        }
    return problems;
}

void PresetManager::applyFactoryScenes (const FactoryPreset& fp)
{
    const juce::ScopedLock sl (lock);
    for (int k = 1; k < kScenes; ++k)
    {
        const auto& over = fp.sceneOverrides[(size_t) k];
        if (over.empty())
            continue;
        ValueMap full = scenes[0];
        for (const auto& [id, v] : over)
        {
            if (id == "+output")
                full[ParamIDs::output] = juce::jlimit (ParamRanges::outputMinDb, ParamRanges::outputMaxDb, full[ParamIDs::output] + v);
            else if (full.find (id) != full.end())
                full[id] = v;
            else
                jassertfalse;   // not a scene parameter (chain order, a typo...)
        }
        // the scenes were written when one set of amp knobs served every channel: a knob they turn goes to the channel
        // the scene plays (CLEAN's own stays as in scene A)
        for (int rig = 0; rig < 2; ++rig)
        {
            const auto chIt = full.find (ParamIDs::ampIdsFor (rig).channel);
            const int ch = chIt != full.end() ? juce::roundToInt (chIt->second) : 0;
            if (ch != 1 && ch != 2)
                continue;
            const auto& clean = ParamIDs::ampKnobsFor (rig, 0);
            const auto& own = ParamIDs::ampKnobsFor (rig, ch);
            const char* const from[] { clean.gain, clean.bass, clean.mid, clean.treble, clean.presence, clean.depth, clean.master };
            const char* const to[] { own.gain, own.bass, own.mid, own.treble, own.presence, own.depth, own.master };
            for (int k = 0; k < 7; ++k)
                if (const auto o = over.find (from[k]); o != over.end() && over.find (to[k]) == over.end() && full.find (to[k]) != full.end())
                {
                    full[to[k]] = o->second;
                    full[from[k]] = scenes[0][from[k]];
                }
        }
        if (auto it = sceneLevelTrims().find (fp.name + "/" + juce::String::charToString ((juce::juce_wchar) ('A' + k))); it != sceneLevelTrims().end())
            full[ParamIDs::output] = juce::jlimit (ParamRanges::outputMinDb, ParamRanges::outputMaxDb, full[ParamIDs::output] + it->second);
        scenes[(size_t) k] = std::move (full);
    }
    sceneNames = fp.sceneNames;
    savedScenes = scenes;
    savedSceneNames = sceneNames;
}

bool PresetManager::isSceneUsed (int index) const
{
    const juce::ScopedLock sl (lock);
    return index == currentScene || ! scenes[(size_t) juce::jlimit (0, kScenes - 1, index)].empty();
}

void PresetManager::selectScene (int index)
{
    const UndoHistory::Suppress playing (undo);   // switching scenes is playing, not an edit
    index = juce::jlimit (0, kScenes - 1, index);
    ValueMap target;
    {
        const juce::ScopedLock sl (lock);
        if (index == currentScene)
            return;
        scenes[(size_t) currentScene] = captureSceneValues();
        if (scenes[(size_t) index].empty())
        {
            // a new scene starts as a copy of the one you come from
            scenes[(size_t) index] = scenes[(size_t) currentScene];
            if (savedScenes[(size_t) index].empty())
                savedScenes[(size_t) index] = scenes[(size_t) index];
        }
        currentScene = index;
        target = scenes[(size_t) index];
    }
    // only what differs: parameters already on the scene's value are left alone
    // (outside the lock: the host hears about these changes and may save meanwhile)
    for (const auto& [id, v] : target)
        if (auto* p = apvts.getParameter (id))
            if (std::abs (p->convertFrom0to1 (p->getValue()) - v) > 1.0e-5f * juce::jmax (1.0f, std::abs (v)))
            {
                p->beginChangeGesture();
                p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->convertTo0to1 (v)));
                p->endChangeGesture();
            }
    syncSceneSnapshot();
    if (auto* p = apvts.getParameter (ParamIDs::scene))
        if (juce::roundToInt (p->convertFrom0to1 (p->getValue())) != index)
            p->setValueNotifyingHost (p->convertTo0to1 ((float) index));
}

void PresetManager::copyCurrentSceneTo (int index)
{
    const UndoHistory::Transaction step (undo, "COPY SCENE", true);
    index = juce::jlimit (0, kScenes - 1, index);
    const juce::ScopedLock sl (lock);
    if (index != currentScene)
        scenes[(size_t) index] = captureSceneValues();
}

void PresetManager::syncSceneSnapshot()
{
    const juce::ScopedLock sl (lock);
    for (const auto& [id, v] : savedScenes[(size_t) currentScene])
        if (auto* p = apvts.getParameter (id))
            snapshot[id] = p->convertTo0to1 (v);
}

juce::var PresetManager::scenesToVar()
{
    const juce::ScopedLock sl (lock);
    scenes[(size_t) currentScene] = captureSceneValues();
    juce::Array<juce::var> list;
    for (const auto& sc : scenes)
    {
        auto* obj = new juce::DynamicObject();
        for (const auto& [id, v] : sc)
            obj->setProperty (id, v);
        list.add (juce::var (obj));
    }
    return list;
}

void PresetManager::scenesFromVar (const juce::var& v, int current)
{
    const juce::ScopedLock sl (lock);
    for (auto& sc : scenes) sc.clear();
    if (auto* list = v.getArray())
        for (int k = 0; k < juce::jmin (kScenes, list->size()); ++k)
            if (auto* obj = (*list)[k].getDynamicObject())
            {
                for (const auto& prop : obj->getProperties())
                    scenes[(size_t) k][prop.name.toString()] = (float) (double) prop.value;
                if (! scenes[(size_t) k].empty())
                    migrateLegacyValues (scenes[(size_t) k]);
            }
    currentScene = juce::jlimit (0, kScenes - 1, current);
    savedScenes = scenes;
}
