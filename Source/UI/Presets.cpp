#include "Presets.h"
#include "../PluginProcessor.h"

namespace phoqer::ui
{
namespace
{
constexpr auto fileExtension = ".phqpreset";
const juce::Identifier presetProperty { "testUiPreset" };     // kept: saved songs store presets under this name

// The factory bank, kept small until the PHOQER voice is redone: INIT plus one sound per voice.
// Voice (0 burp, 1 squeal, 2 groan), mode (0 call, 1 honk, 2 bark, 3 wail, 4 murmur), then the seven
// sound knobs, then GLIDE (ms) where a preset slides. Names start with the voice: BRP, SQL, GRN.
struct BuiltIn { const char* name; int voice, mode; float boom, air, bark, space, vowel, detune, tide, glide = 0.0f; };
constexpr BuiltIn builtIns[] {
    { "INIT",             0, 0, 0.50f, 0.25f, 0.35f, 0.00f, 0.35f, 0.00f, 0.25f },
    { "BRP FISH DEMAND",  0, 2, 0.75f, 0.15f, 0.80f, 0.20f, 0.30f, 0.10f, 0.20f },
    { "BRP HARBOUR BASS", 0, 0, 0.80f, 0.05f, 0.45f, 0.15f, 0.20f, 0.00f, 0.15f },
    { "BRP FOGHORN",      0, 3, 0.90f, 0.10f, 0.20f, 0.50f, 0.15f, 0.25f, 0.30f, 250.0f },
    { "BRP GRUMBLE",      0, 4, 0.65f, 0.10f, 0.30f, 0.10f, 0.25f, 0.10f, 0.35f },
    { "BRP PIER RIOT",    0, 1, 0.55f, 0.20f, 0.90f, 0.25f, 0.50f, 0.35f, 0.40f },
    { "SQL BEACH SOLO",   1, 3, 0.25f, 0.50f, 0.20f, 0.40f, 0.70f, 0.12f, 0.45f, 120.0f },
    { "SQL PUP",          1, 0, 0.15f, 0.30f, 0.30f, 0.15f, 0.80f, 0.00f, 0.50f },
    { "SQL KLAXON",       1, 1, 0.35f, 0.10f, 0.70f, 0.10f, 0.60f, 0.15f, 0.20f },
    { "SQL PUP CHOIR",    1, 0, 0.30f, 0.35f, 0.20f, 0.55f, 0.55f, 0.80f, 0.55f },
    { "SQL GOSSIP",       1, 4, 0.30f, 0.20f, 0.40f, 0.20f, 0.65f, 0.10f, 0.60f },
    { "GRN TAX AUDIT",    2, 4, 0.60f, 0.25f, 0.15f, 0.35f, 0.25f, 0.20f, 0.60f },
    { "GRN NIGHT TIDE",   2, 0, 0.55f, 0.20f, 0.10f, 0.60f, 0.30f, 0.20f, 0.50f },
    { "GRN SIREN SONG",   2, 3, 0.45f, 0.15f, 0.15f, 0.70f, 0.40f, 0.30f, 0.70f, 200.0f },
    { "GRN ICE CAVE",     2, 0, 0.70f, 0.30f, 0.05f, 0.90f, 0.20f, 0.45f, 0.35f },
    { "GRN HONK SHOW",    2, 1, 0.50f, 0.10f, 0.60f, 0.25f, 0.45f, 0.10f, 0.30f },
};

// KYRAX's bank, listed only once KYRAX is installed and unlocked on this computer. Each one plays the
// installed KYRAX (GROAN is the stand-in a saved copy names) and sets YAP, NITRO and GLIDE as well.
// Mode, the seven sound knobs, GLIDE (ms), YAP, NITRO, its three notes, level, WIDTH, STRUM (ms), DETUNE (ct),
// then ARP where a preset plays one: RATE (0 1/4 .. 4 1/8T), PATTERN (0 UP .. 4 AS PLAYED), GATE, SWING, OCTAVES.
struct KyraxBuiltIn { const char* name; int mode; float boom, air, bark, space, vowel, detune, tide, glide; bool yap, nitro;
                      int note1, note2, note3; float level, width, strum, cents;
                      bool arp = false; int arpRate = 2, arpPattern = 0; float arpGate = 0.6f, arpSwing = 0.0f; int arpOctaves = 1; };
constexpr KyraxBuiltIn kyraxBuiltIns[] {
    { "KYX TALK SHOW",   0, 0.55f, 0.20f, 0.40f, 0.20f, 0.50f, 0.00f, 0.30f,  0.0f, true,  false,  7, 12,   0, 0.7f, 0.6f, 12.0f,  0.0f },
    { "KYX POWER STACK", 2, 0.70f, 0.10f, 0.70f, 0.15f, 0.35f, 0.00f, 0.20f,  0.0f, false, true,   7, 12,   0, 0.7f, 0.6f,  0.0f,  0.0f },
    { "KYX MEGA CHOIR",  0, 0.50f, 0.30f, 0.15f, 0.60f, 0.40f, 0.20f, 0.50f,  0.0f, false, true,  12, 19, -12, 0.6f, 0.9f,  0.0f, 12.0f },
    { "KYX HARP RISE",   0, 0.45f, 0.25f, 0.25f, 0.45f, 0.50f, 0.00f, 0.35f,  0.0f, false, true,  12, 19,  24, 0.6f, 0.9f, 80.0f,  0.0f },
    { "KYX DOUBLE TALK", 0, 0.60f, 0.20f, 0.35f, 0.30f, 0.60f, 0.00f, 0.40f, 80.0f, true,  true,  12,  0,   0, 0.6f, 0.5f,  0.0f,  0.0f },
    { "KYX ARCADE",      0, 0.50f, 0.25f, 0.30f, 0.25f, 0.45f, 0.00f, 0.30f,  0.0f, false, false,  7, 12,   0, 0.7f, 0.6f, 12.0f,  0.0f, true, 2, 0, 0.50f, 0.00f, 2 },
    { "KYX CHATTER",     0, 0.55f, 0.20f, 0.35f, 0.20f, 0.55f, 0.00f, 0.40f,  0.0f, true,  false,  7, 12,   0, 0.7f, 0.6f, 12.0f,  0.0f, true, 1, 2, 0.70f, 0.35f, 1 },
    { "KYX STAIRCASE",   2, 0.65f, 0.10f, 0.60f, 0.20f, 0.35f, 0.00f, 0.25f,  0.0f, false, true,   7, 12,   0, 0.7f, 0.6f, 12.0f,  0.0f, true, 2, 4, 0.35f, 0.00f, 2 },
};

bool same(float a, float b) { return std::abs(a - b) < 0.0015f; }

// A preset file from disk; false when it isn't one.
bool readPreset(const juce::File& f, Preset& p)
{
    const auto xml = juce::parseXML(f);
    if (xml == nullptr || ! xml->hasTagName("PHOQERPRESET")) return false;
    // In PHOQER's own folder the file's name counts, so a copied or renamed file is its own preset.
    const auto fileName = f.getFileNameWithoutExtension();
    p.name = (f.getParentDirectory() == PresetLibrary::folder() ? fileName : xml->getStringAttribute("name", fileName)).toUpperCase();
    p.file = f;
    p.voiceSelection = xml->getStringAttribute("loadedVoiceSelection");
    p.arpLanes = PhoqerAudioProcessor::canonicalArpLanes(xml->getStringAttribute("arpLanes"));
    for (auto* e : xml->getChildWithTagNameIterator("PARAM"))
        if (const auto value = static_cast<float>(e->getDoubleAttribute("value")); std::isfinite(value))     // "nan" in a damaged file would crash the engine
            p.values[e->getStringAttribute("id")] = value;
    return true;
}
}

PresetLibrary::PresetLibrary(PhoqerAudioProcessor& p) : processor(p),state(p.getParameters())
{
    refresh();
    // Pick up the preset the session was using, without re-applying it.
    const auto name = state.state.getProperty(presetProperty, "INIT").toString();
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == name) { current = static_cast<int>(i); loaded = presets[i]; hasLoaded = true; break; }
}

juce::File PresetLibrary::folder()
{
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("PHOQER").getChildFile("Presets");
}

juce::StringArray PresetLibrary::parameterIds()
{
    return { "character", "behavior", "boom", "air", "bark", "space", "vowel", "detune", "tide", "glide", "wailBend", "wailHold", "mono",
             "yap", "nitro", "nitroNote1", "nitroNote2", "nitroNote3", "nitroLevel1", "nitroLevel2", "nitroLevel3",
             "nitroWidth", "nitroStrum", "nitroDetune", "arp", "arpRate", "arpPattern", "arpHold", "arpGate", "arpSwing", "arpOctaves",
             "attack", "room", "roomLength", "roomTone", "roomWidth", "roomDuck", "release", "honkSpeed", "barkSpeed" };
}

void PresetLibrary::refresh()
{
    const auto currentName = current >= 0 && current < static_cast<int>(presets.size()) ? presets[static_cast<size_t>(current)].name : juce::String();
    presets.clear();
    for (const auto& b : builtIns)
    {
        Preset p;
        p.name = b.name;
        p.arpLanes = PhoqerAudioProcessor::canonicalArpLanes({});
        p.values = { { "character", static_cast<float>(b.voice) }, { "behavior", static_cast<float>(b.mode) }, { "boom", b.boom },
                     { "air", b.air }, { "bark", b.bark }, { "space", b.space }, { "vowel", b.vowel }, { "detune", b.detune }, { "tide", b.tide },
                     { "glide", b.glide }, { "mono", 0.0f } };
        presets.push_back(p);
    }
    if (processor.getVoices().hasLoadedVoice())
        for (const auto& b : kyraxBuiltIns)
        {
            Preset p;
            p.name = b.name;
            p.voiceSelection = R"({"selected":true})";     // the installed KYRAX
            p.arpLanes = PhoqerAudioProcessor::canonicalArpLanes({});
            p.values = { { "character", 2.0f }, { "behavior", static_cast<float>(b.mode) }, { "boom", b.boom }, { "air", b.air },
                         { "bark", b.bark }, { "space", b.space }, { "vowel", b.vowel }, { "detune", b.detune }, { "tide", b.tide },
                         { "glide", b.glide }, { "yap", b.yap ? 1.0f : 0.0f }, { "nitro", b.nitro ? 1.0f : 0.0f },
                         { "nitroNote1", static_cast<float>(b.note1) }, { "nitroNote2", static_cast<float>(b.note2) },
                         { "nitroNote3", static_cast<float>(b.note3) }, { "nitroLevel1", b.level }, { "nitroLevel2", b.level },
                         { "nitroLevel3", b.level }, { "nitroWidth", b.width }, { "nitroStrum", b.strum }, { "nitroDetune", b.cents },
                         { "mono", 0.0f } };
            if (b.arp)
                p.values.insert({ { "arp", 1.0f }, { "arpRate", static_cast<float>(b.arpRate) }, { "arpPattern", static_cast<float>(b.arpPattern) },
                                  { "arpGate", b.arpGate }, { "arpSwing", b.arpSwing }, { "arpOctaves", static_cast<float>(b.arpOctaves) } });
            presets.push_back(p);
        }
    auto files = folder().findChildFiles(juce::File::findFiles, false, juce::String("*") + fileExtension);
    files.sort();
    for (const auto& f : files)
        if (Preset p; readPreset(f, p)) presets.push_back(p);
    current = -1;
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == currentName) current = static_cast<int>(i);
}

Preset PresetLibrary::capture(const juce::String& name) const
{
    Preset p;
    p.name = name;
    p.voiceSelection=processor.getVoices().captureVoiceSelection();
    p.arpLanes = processor.saveArpLanes();
    for (const auto& id : parameterIds())
        if (auto* param = state.getParameter(id))
            p.values[id] = param->convertFrom0to1(param->getValue());
    return p;
}

void PresetLibrary::apply(const Preset& p)
{
    for (const auto* id : { "glide", "wailBend", "wailHold", "mono", "yap", "nitro", "nitroNote1", "nitroNote2", "nitroNote3", "nitroLevel1",
                            "nitroLevel2", "nitroLevel3", "nitroWidth", "nitroStrum", "nitroDetune",
                            "arp", "arpRate", "arpPattern", "arpHold", "arpGate", "arpSwing", "arpOctaves", "attack",
                            "room", "roomLength", "roomTone", "roomWidth", "roomDuck", "release", "honkSpeed", "barkSpeed" })     // older presets predate these: the default, not the last one
        if (p.values.find(id) == p.values.end())
            if (auto* param = state.getParameter(id))
            {
                param->beginChangeGesture();
                param->setValueNotifyingHost(param->getDefaultValue());
                param->endChangeGesture();
            }
    for (const auto& [id, value] : p.values)     // a preset file can only set the sound, never OUTPUT
        if (auto* param = state.getParameter(id); param != nullptr && parameterIds().contains(id))
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(param->convertTo0to1(value));
            param->endChangeGesture();
        }
    processor.loadArpLanes(p.arpLanes);     // a preset without lanes (older, or a built-in): all full
    // The voice last, as a song restores it: a locked paid voice names the preset's own free voice
    // as the stand-in, not the one that was playing before.
    processor.getVoices().restoreVoiceSelection(p.voiceSelection);
    processor.getVoices().notifyVoiceChange();
}

void PresetLibrary::remember(const juce::String& name)
{
    state.state.setProperty(presetProperty, name, nullptr);
}

void PresetLibrary::load(int index)
{
    if (! juce::isPositiveAndBelow(index, static_cast<int>(presets.size()))) return;
    current = index;
    loaded = presets[static_cast<size_t>(index)];
    hasLoaded = true;
    apply(loaded);
    remember(loaded.name);
}

bool PresetLibrary::loadFile(const juce::File& f)
{
    Preset p;
    if (! readPreset(f, p)) return false;
    apply(p);
    loaded = p;
    hasLoaded = true;
    remember(p.name);
    refresh();
    current = -1;     // a file from elsewhere has no place in the list
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].file == f) current = static_cast<int>(i);
    return true;
}

void PresetLibrary::revert()
{
    if (hasLoaded) apply(loaded);
}

juce::String PresetLibrary::loadedName() const
{
    return hasLoaded ? loaded.name : juce::String();
}

void PresetLibrary::select(const juce::String& name)
{
    if (hasLoaded && loaded.name == name) return;
    const int index = find(name);
    hasLoaded = index >= 0;
    current = index;
    if (hasLoaded) loaded = presets[static_cast<size_t>(index)];
    remember(name);
}

juce::String PresetLibrary::cleanName(const juce::String& raw)
{
    return raw.toUpperCase().retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_").trim().substring(0, 24);
}

int PresetLibrary::find(const juce::String& name) const
{
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == name) return static_cast<int>(i);
    return -1;
}

bool PresetLibrary::isBuiltIn(int index) const
{
    return juce::isPositiveAndBelow(index, static_cast<int>(presets.size())) && presets[static_cast<size_t>(index)].file == juce::File();
}

bool PresetLibrary::save(const juce::String& rawName)
{
    const auto name = cleanName(rawName);
    if (name.isEmpty()) return false;
    const auto p = capture(name);
    juce::XmlElement xml("PHOQERPRESET");
    xml.setAttribute("name", name);
    xml.setAttribute("version", 1);
    xml.setAttribute("loadedVoiceSelection",p.voiceSelection);
    xml.setAttribute("arpLanes", p.arpLanes);
    for (const auto& [id, value] : p.values)
    {
        auto* e = xml.createNewChildElement("PARAM");
        e->setAttribute("id", id);
        e->setAttribute("value", value);
    }
    folder().createDirectory();
    const auto file = folder().getChildFile(name + fileExtension);
    if (! xml.writeTo(file)) return false;
    loaded = p;
    hasLoaded = true;
    remember(name);
    refresh();
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == name) current = static_cast<int>(i);
    return true;
}

bool PresetLibrary::isDirty() const
{
    if (! hasLoaded) return false;
    // Parsed once per loaded preset. Holding the string keeps its buffer alive, so a new preset's
    // text can never reuse the same address.
    if (loaded.voiceSelection.getCharPointer().getAddress() != parsedSelection.getCharPointer().getAddress())
    {
        parsedSelection = loaded.voiceSelection;
        const auto voice = juce::JSON::parse(parsedSelection);
        parsedSelected = static_cast<bool>(voice["selected"]);
        parsedHash = voice["hash"].toString();
    }
    if(parsedSelected!=(processor.getVoices().getVisualVoice()==3))return true;
    if(processor.getVoices().getVisualVoice()==3&&parsedHash.isNotEmpty()&&parsedHash!=processor.getVoices().loadedVoiceHash())return true;     // no hash: the installed KYRAX (a built-in)
    if (loaded.arpLanes.isNotEmpty() && loaded.arpLanes != processor.saveArpLanes()) return true;
    for (const auto& [id, value] : loaded.values)
        if (auto* param = state.getParameter(id); param != nullptr && ! same(param->convertFrom0to1(param->getValue()), value))
            return true;
    return false;
}

juce::String PresetLibrary::numbered(int index, const juce::String& name)
{
    return (index >= 0 ? juce::String(index + 1).paddedLeft('0', 3) : juce::String("---")) + "  " + name;
}

juce::String PresetLibrary::displayName() const
{
    if (! hasLoaded) return numbered(-1, "UNSAVED");
    return numbered(current, loaded.name) + (isDirty() ? " *" : "");
}
}
