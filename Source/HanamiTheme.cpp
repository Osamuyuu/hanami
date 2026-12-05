#include "HanamiTheme.h"

#include <atomic>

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
        o.millisecondsBeforeSaving = -1;   // saved explicitly in setTheme()
        return o;
    }

    juce::Colour c (juce::uint32 argb) { return juce::Colour (argb); }

    // White and cherry-blossom pink (the default).
    Palette makeSakura()
    {
        Palette p;
        p.light = true;
        p.bg = c (0xfffffafc);
        p.bar = c (0xfffbe4ec);
        p.field = c (0xffffffff);
        p.line = c (0xffefd0dc);
        p.text = c (0xff5a3947);
        p.textDim = c (0xff7f5767);      // deep enough for small labels on the light background
        p.title = c (0xffd65a86);
        p.accent = c (0xffec85a6);
        p.accentText = c (0xffc54a78);
        p.knobTrack = c (0xfff6dde6);
        p.knobTop = c (0xffffffff);
        p.knobBottom = c (0xfff9e6ed);
        p.knobRim = c (0xffebc6d4);
        p.knobPointer = c (0xffc54a78);
        p.knobShadow = c (0x2a8c4766);
        p.buttonOn = c (0xfff8c6d6);
        p.buttonOnText = c (0xff6a2843);
        p.bypassOn = c (0xffef8396);
        p.popupBg = c (0xfffff7fa);
        p.popupHighlight = c (0xfff9d6e2);
        p.popupHighlightText = c (0xff4a2633);
        p.editorBg = c (0xffffffff);
        p.thresh = c (0xffe2a71e);
        p.threshText = c (0xffa7720b);
        p.gr = c (0xff5aaee6);           // sky blue
        p.grFill = c (0x335aaee6);
        p.grText = c (0xff2476b3);       // deeper sky blue: numbers must read on the light background
        p.inTop = c (0x80f3a9c0);      // lighter than the gain reduction so the two read apart
        p.inBottom = c (0x30f9cdd9);
        p.outLine = c (0xff8c4766);
        p.meterWell = c (0xfff8e7ee);
        p.meterLow = c (0xfff6b6c9);
        p.meterHigh = c (0xffd9466f);
        p.meterClip = c (0xffd23a5f);
        p.petal = c (0x26f08aad);
        p.petalCentre = c (0xffe8a3b8);
        p.flowerEye = c (0xffc54a78);
        p.readoutBg = c (0xf5ffffff);
        p.readoutLine = c (0xffefd0dc);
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
        p.line = c (0xff1f2430);
        p.text = c (0xffc9ced8);
        p.textDim = c (0xff8b93a3);      // a little lighter than Tamer's, so small labels read
        p.title = c (0xfff2a93b);
        p.accent = c (0xfff2a93b);
        p.accentText = c (0xfff2a93b);
        p.knobTrack = c (0xff262b36);
        p.knobTop = c (0xff2c313d);
        p.knobBottom = c (0xff14171e);
        p.knobRim = c (0xff3a404d);
        p.knobPointer = juce::Colours::white.withAlpha (0.9f);
        p.knobShadow = juce::Colours::transparentBlack;
        p.buttonOn = c (0xff2f6f4a);
        p.buttonOnText = juce::Colours::white;
        p.bypassOn = c (0xff8a3b3b);
        p.popupBg = c (0xff151924);
        p.popupHighlight = c (0xff2a3040);
        p.popupHighlightText = juce::Colours::white;
        p.editorBg = c (0xff151924);
        p.thresh = c (0xfff5c518);
        p.threshText = c (0xfff5c518);
        p.gr = c (0xff6cc6ff);           // sky blue
        p.grFill = c (0x386cc6ff);
        p.grText = c (0xff6cc6ff);
        p.inTop = c (0xd9474d5c);
        p.inBottom = c (0x40474d5c);
        p.outLine = c (0xffe6e6e6);
        p.meterWell = c (0xff10131b);
        p.meterLow = c (0xff3fbf5f);
        p.meterHigh = c (0xffe0483e);
        p.meterClip = c (0xffe0483e);
        p.petal = juce::Colours::transparentBlack;
        p.petalCentre = c (0xfff2a93b);
        p.flowerEye = c (0xff10131b);
        p.readoutBg = c (0xe0151924);
        p.readoutLine = juce::Colours::transparentBlack;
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

ThemeId ThemeManager::loadSaved()
{
    const auto file = getSettingsFile();
    if (! file.existsAsFile())
        return ThemeId::Sakura;
    juce::PropertiesFile props (file, settingsOptions());
    return props.getValue ("theme") == themeName (ThemeId::Dark) ? ThemeId::Dark : ThemeId::Sakura;
}

ThemeManager::ThemeManager()
{
    gTheme = (int) loadSaved();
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
    fileTime = t;
    fileSize = size;
    const auto saved = loadSaved();
    if (saved != currentTheme())
    {
        gTheme = (int) saved;
        sendSynchronousChangeMessage();
    }
}

void ThemeManager::setTheme (ThemeId id)
{
    gTheme = (int) id;
    {
        juce::PropertiesFile props (getSettingsFile(), settingsOptions());
        props.setValue ("theme", themeName (id));
        props.saveIfNeeded();
    }
    noteFile();
    sendSynchronousChangeMessage();
}

} // namespace hanami
