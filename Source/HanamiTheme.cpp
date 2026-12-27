#include "HanamiTheme.h"

#include <atomic>
#include <cmath>
#include <iterator>

namespace hanami
{

namespace
{
    std::atomic<int> gTheme { (int) ThemeId::Sakura };

    juce::File& settingsFileOverride()
    {
        static juce::File f;
        return f;
    }

    juce::PropertiesFile::Options settingsOptions()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "Hanami";
        o.filenameSuffix = ".settings";
        o.folderName = "Hanami";
        o.osxLibrarySubFolder = "Application Support";
        o.storageFormat = juce::PropertiesFile::storeAsXML;
        o.millisecondsBeforeSaving = -1;   // saved explicitly in ThemeManager::save()
        return o;
    }

    juce::Colour c (juce::uint32 argb) { return juce::Colour (argb); }

    // White and cherry-blossom pink (the default). Every text colour is at least 4.5 : 1 against what it is written
    // on, everything that shows a value (lines, pointers, bars) at least 3 : 1 (measured by tools/HanamiUiShot).
    Palette makeSakura()
    {
        Palette p;
        p.light = true;
        p.bg = c (0xfffffafc);
        p.bar = c (0xfffbe4ec);
        p.field = c (0xffffffff);
        p.line = c (0xffefd0dc);
        p.outline = c (0xffe2b1c4);
        p.text = c (0xff4f2f3d);
        p.textDim = c (0xff755060);
        p.title = c (0xffb63363);
        p.accent = c (0xffd95583);
        p.accentText = c (0xffb1386a);
        p.knobTrack = c (0xfff8e6ed);
        p.knobTop = c (0xffffffff);
        p.knobBottom = c (0xfffbeaf0);
        p.knobRim = c (0xffe6b9ca);
        p.knobPointer = c (0xffb8396a);
        p.knobShadow = c (0x2a8c4766);
        p.buttonOn = c (0xfff6b6cc);
        p.buttonOnText = c (0xff4f1c31);
        p.buttonOnLine = c (0xffd95583);
        p.warnOn = c (0xffc43a5d);
        p.warnOnText = juce::Colours::white;
        p.popupBg = c (0xfffff7fa);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.thresh = c (0xffb07a00);
        p.threshHalo = c (0xd9ffffff);
        p.threshText = c (0xff855900);
        p.gr = c (0xff2676b3);           // sky blue, deep enough to read as a line
        p.grBar = c (0xff2f8fce);
        p.grFill = c (0x2e5aaee6);
        p.grText = c (0xff1f6dab);
        p.grOff = c (0xff7a8a99);
        p.grOffFill = c (0x187a8a99);
        p.inTop = c (0x66f3a9c0);        // lighter than the gain reduction so the two read apart
        p.inBottom = c (0x2af9cdd9);
        p.inLine = c (0xffcb5580);
        p.outLine = c (0xff6b2a49);
        p.meterWell = c (0xfffbeef3);
        p.meterLow = c (0xffd55f89);
        p.meterHigh = c (0xffb02555);
        p.over = c (0xffc8102e);
        p.overText = juce::Colours::white;
        p.petal = c (0x26f08aad);
        p.petalCentre = c (0xffe8a3b8);
        p.flowerEye = c (0xffc54a78);
        p.readoutBg = c (0xf5ffffff);
        p.readoutLine = c (0xffe2b1c4);
        return p;
    }

    // The look of Tamer's Dark theme (amber accents, green "on" buttons, no decoration); gain reduction in sky blue.
    Palette makeDark()
    {
        Palette p;
        p.light = false;
        p.bg = c (0xff0a0c12);
        p.bar = c (0xff10131b);
        p.field = c (0xff10131b);
        p.line = c (0xff262c39);
        p.outline = c (0xff3a4252);
        p.text = c (0xffd5dae3);
        p.textDim = c (0xff9ba4b4);
        p.title = c (0xfff2a93b);
        p.accent = c (0xfff2a93b);
        p.accentText = c (0xfff2a93b);
        p.knobTrack = c (0xff262b36);
        p.knobTop = c (0xff2c313d);
        p.knobBottom = c (0xff14171e);
        p.knobRim = c (0xff3a404d);
        p.knobPointer = juce::Colours::white;
        p.knobShadow = juce::Colours::transparentBlack;
        p.buttonOn = c (0xff2f6f4a);
        p.buttonOnText = juce::Colours::white;
        p.buttonOnLine = c (0xff58a77b);
        p.warnOn = c (0xffa63c3c);
        p.warnOnText = juce::Colours::white;
        p.popupBg = c (0xff151924);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.thresh = c (0xfff5c518);
        p.threshHalo = c (0xb010131b);
        p.threshText = c (0xfff5c518);
        p.gr = c (0xff6cc6ff);           // sky blue
        p.grBar = c (0xff6cc6ff);
        p.grFill = c (0x386cc6ff);
        p.grText = c (0xff6cc6ff);
        p.grOff = c (0xff728394);
        p.grOffFill = c (0x20728394);
        p.inTop = c (0xd9474d5c);
        p.inBottom = c (0x40474d5c);
        p.inLine = c (0xff8f9ab2);
        p.outLine = c (0xfff0f0f0);
        p.meterWell = c (0xff1c212c);
        p.meterLow = c (0xff3fbf5f);
        p.meterHigh = c (0xffe0483e);
        p.over = c (0xffd32f2f);
        p.overText = juce::Colours::white;
        p.petal = juce::Colours::transparentBlack;
        p.petalCentre = c (0xfff2a93b);
        p.flowerEye = c (0xff10131b);
        p.readoutBg = c (0xf0151924);
        p.readoutLine = c (0xff3a4252);
        return p;
    }
}

const Palette& paletteFor (ThemeId id) noexcept
{
    static const Palette sakura = makeSakura();
    static const Palette dark = makeDark();
    return id == ThemeId::Dark ? dark : sakura;
}

const char* themeName (ThemeId id) noexcept
{
    return id == ThemeId::Dark ? "Dark" : "Sakura";
}

const char* viewName (ViewId id) noexcept
{
    return id == ViewId::Full ? "Full" : "Simple";
}

ThemeId currentTheme() noexcept
{
    return gTheme.load() == (int) ThemeId::Dark ? ThemeId::Dark : ThemeId::Sakura;
}

const Palette& pal() noexcept
{
    return paletteFor (currentTheme());
}

//==============================================================================
juce::File ThemeManager::getSettingsFile()
{
    if (settingsFileOverride() != juce::File())
        return settingsFileOverride();
    return settingsOptions().getDefaultFile();
}

void ThemeManager::setSettingsFileForTesting (const juce::File& f)
{
    settingsFileOverride() = f;
}

std::optional<ThemeManager::Choices> ThemeManager::readFile()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return {};
    juce::PropertiesFile props (file, settingsOptions());
    if (! props.isValidFile())
        return {};
    Choices c;
    c.theme = props.getValue ("theme") == themeName (ThemeId::Dark) ? ThemeId::Dark : ThemeId::Sakura;
    c.view = props.getValue ("view") == viewName (ViewId::Full) ? ViewId::Full : ViewId::Simple;
    const float s = (float) props.getDoubleValue ("scale", 1.0);
    for (float k : kScales)
        if (std::abs (s - k) < 0.01f)       // (anything else, "nan" too, is 100 %)
            c.scale = k;
    return c;
}

ThemeId ThemeManager::loadSaved()     { return readFile().value_or (Choices()).theme; }
float ThemeManager::loadSavedScale()  { return readFile().value_or (Choices()).scale; }
ViewId ThemeManager::loadSavedView()  { return readFile().value_or (Choices()).view; }

ThemeManager::ThemeManager()
{
    const auto c = readFile();
    const auto start = c.value_or (Choices());
    gTheme = (int) start.theme;
    scale = start.scale;
    view = start.view;
    if (c.has_value())
        noteFile();         // (a file that could not be read is looked at again a second later)
}

// One key at a time, into the file as it is now: what another copy of the plug-in has saved meanwhile stays. Where there is
// nothing to keep (no file, or a damaged one) everything is written.
void ThemeManager::save (const char* key, const juce::var& value)
{
    const auto file = getSettingsFile();
   #if JUCE_WINDOWS
    // Windows does not replace a file that cannot be written: JUCE would try again and again for a second, and the window
    // would stand still. The choice then lasts until the DAW is closed.
    const bool canSave = ! file.existsAsFile() || file.hasWriteAccess();
   #else
    const bool canSave = true;      // (such a file is replaced all the same)
   #endif
    if (canSave)
    {
        juce::PropertiesFile props (file, settingsOptions());
        if (! file.existsAsFile() || ! props.isValidFile())
        {
            props.setValue ("theme", themeName (currentTheme()));
            props.setValue ("scale", (double) scale);
            props.setValue ("view", viewName (view));
        }
        props.setValue (key, value);
        props.saveIfNeeded();
    }
    noteFile();
}

void ThemeManager::noteFile()
{
    const auto file = getSettingsFile();
    fileTime = file.getLastModificationTime().toMilliseconds();
    fileSize = file.existsAsFile() ? file.getSize() : -1;
}

void ThemeManager::syncWithFile()
{
    const auto file = getSettingsFile();
    const auto t = file.getLastModificationTime().toMilliseconds();
    const auto size = file.existsAsFile() ? file.getSize() : -1;
    if (t == fileTime && size == fileSize)
        return;
    const auto saved = readFile();
    if (! saved.has_value())
        return;             // gone, damaged, half written or held by another program: the window stays as it is, the next look decides
    fileTime = t;
    fileSize = size;
    if (saved->theme != currentTheme() || std::abs (saved->scale - scale) > 1.0e-4f || saved->view != view)
    {
        gTheme = (int) saved->theme;
        scale = saved->scale;
        view = saved->view;
        sendSynchronousChangeMessage();
    }
}

void ThemeManager::setScale (float s)
{
    scale = juce::jlimit (kScales[0], kScales[std::size (kScales) - 1], s);
    save ("scale", (double) scale);
    sendSynchronousChangeMessage();
}

void ThemeManager::setView (ViewId id)
{
    view = id;
    save ("view", viewName (id));
    sendSynchronousChangeMessage();
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    save ("theme", themeName (id));
    sendSynchronousChangeMessage();
}

} // namespace hanami
