// Test host: loads the built VST3 (on macOS also the Audio Unit) through JUCE's plug-in hosting, sets parameters by name,
// processes a WAV with fixed or random block sizes, writes a float WAV, optional state round trip.
// usage: HanamiHost plugin.vst3 in.wav out.wav [Name=Value ...] [--block N] [--random] [--state] [--sc sidechain.wav]
//        [--reset] [--at SAMPLE Name=Value ...] [--save-state FILE] [--load-state FILE]
// --reset       processes the input once, resets the plug-in, then processes it again and writes that second pass.
//               VST3: reset() of JUCE's VST3 hosting, which calls the plug-in's reset() and then prepares it again.
//               Audio Unit: AudioUnitReset (tools/HanamiHostAU.cpp), as JUCE's Audio Unit hosting has no reset().
// --at          changes a parameter while processing, at the first block that starts at or after SAMPLE
// --save-state  writes the plug-in state to FILE after processing; --load-state restores FILE before the
//               parameters given on the command line are set, and lists every parameter value
// --sc feeds sidechain.wav (mono or stereo, zero-padded / cut to the input length) to the plug-in's sidechain bus;
// without it the sidechain bus (if the plug-in has one) is left switched off.
// Paths may hold any characters. Exit code 0 = the output file has been written.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#if JUCE_MAC
int hanamiHostResetAudioUnit (void* audioUnit);   // tools/HanamiHostAU.cpp: AudioUnitReset, returns its OSStatus
#else
static int hanamiHostResetAudioUnit (void*) { return -1; }   // there are no Audio Units to host here
#endif

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> hanamiToolArguments();   // tools/HanamiHostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

static StringArray commandLine ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    StringArray a;
   #if JUCE_WINDOWS
    for (const auto& s : hanamiToolArguments())
        a.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        a.add (String::fromUTF8 (argv[i]));
   #endif
    return a;
}

int main (int mainArgc, char* mainArgv[])
{
    ScopedJuceInitialiser_GUI init;
    const auto argv = commandLine (mainArgc, mainArgv);
    const int argc = argv.size();
    if (argc < 4)
    {
        say ("usage: HanamiHost plugin.vst3 in.wav out.wav [Name=Value ...] [--block N] [--random] [--state] [--sc sc.wav]");
        return 1;
    }

    const String pluginPath (argv[1]), inPath (argv[2]), outPath (argv[3]);
    StringArray args;
    for (int i = 4; i < argc; ++i)
        args.add (argv[i]);
    int block = 512;
    bool randomBlocks = false, stateTest = false, stressQ = false, resetTest = false;
    String scPath, saveStatePath, loadStatePath;
    StringPairArray params;
    struct Timed { int pos; String name, value; bool done; };
    std::vector<Timed> timed;
    for (int i = 4; i < argc; ++i)
    {
        const String a (argv[i]);
        if (a == "--block" && i + 1 < argc)  block = String (argv[++i]).getIntValue();
        else if (a == "--random")            randomBlocks = true;
        else if (a == "--state")             stateTest = true;
        else if (a == "--stressq")           stressQ = true;
        else if (a == "--reset")             resetTest = true;
        else if (a == "--save-state" && i + 1 < argc) saveStatePath = String (argv[++i]);
        else if (a == "--load-state" && i + 1 < argc) loadStatePath = String (argv[++i]);
        else if (a == "--at" && i + 2 < argc)
        {
            const int pos = String (argv[++i]).getIntValue();
            const String kv (argv[++i]);
            timed.push_back ({ pos, kv.upToFirstOccurrenceOf ("=", false, false), kv.fromFirstOccurrenceOf ("=", false, false), false });
        }
        else if (a == "--sc" && i + 1 < argc) scPath = String (argv[++i]);
        else if (a.contains ("="))           params.set (a.upToFirstOccurrenceOf ("=", false, false),
                                                         a.fromFirstOccurrenceOf ("=", false, false));
    }

    AudioFormatManager afm;
    afm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> reader (afm.createReaderFor (File (inPath)));
    if (reader == nullptr) { say ("cannot read " + inPath); return 2; }
    const int nCh = (int) reader->numChannels;
    const double sr = reader->sampleRate;
    const int len = (int) reader->lengthInSamples;
    AudioBuffer<float> in (nCh, len);
    reader->read (&in, 0, len, 0, true, true);

    int nSc = 0;
    AudioBuffer<float> scIn;
    if (scPath.isNotEmpty())
    {
        std::unique_ptr<AudioFormatReader> scReader (afm.createReaderFor (File (scPath)));
        if (scReader == nullptr) { say ("cannot read " + scPath); return 2; }
        if (scReader->sampleRate != sr) { say ("sidechain sample rate differs from the input"); return 2; }
        nSc = jmin (2, (int) scReader->numChannels);
        scIn.setSize (nSc, len);
        scIn.clear();
        scReader->read (&scIn, 0, (int) jmin<int64> (scReader->lengthInSamples, (int64) len), 0, true, nSc > 1);
    }

    AudioPluginFormatManager pfm;
    addDefaultFormatsToManager (pfm);
    OwnedArray<PluginDescription> types;
    for (auto* f : pfm.getFormats())   // VST3 (.vst3) or, on macOS, AudioUnit (.component)
        if (f->fileMightContainThisPluginType (pluginPath))
            f->findAllTypesForFile (types, pluginPath);
    if (types.isEmpty()) { say ("SCAN FAILED"); return 3; }
    say ("format: " + types[0]->pluginFormatName);

    String err;
    auto inst = pfm.createPluginInstance (*types[0], sr, block, err);
    if (inst == nullptr) { say ("CREATE FAILED: " + err); return 4; }
    say ("loaded: " + inst->getName() + " | vendor " + types[0]->manufacturerName + " | version " + types[0]->version
         + " | category " + types[0]->category);

    AudioProcessor::BusesLayout layout;
    const auto set = nCh == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo();
    layout.inputBuses.add (set);
    layout.outputBuses.add (set);
    if (inst->getBusCount (true) > 1)
        layout.inputBuses.add (nSc == 0 ? AudioChannelSet::disabled()
                                        : (nSc == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo()));
    else if (nSc > 0) { say ("plug-in has no sidechain bus"); return 5; }
    if (! inst->setBusesLayout (layout))
    {
        // Audio Units cannot switch an input bus off: keep the sidechain bus on and feed it silence,
        // which is what an unconnected sidechain is for the plug-in anyway
        bool ok = false;
        if (nSc == 0 && inst->getBusCount (true) > 1)
        {
            layout.inputBuses.getReference (1) = set;
            if ((ok = inst->setBusesLayout (layout)))
            {
                nSc = set.size();
                scIn.setSize (nSc, len);
                scIn.clear();
                say ("sidechain bus cannot be switched off in this format: feeding it silence");
            }
        }
        if (! ok) { say ("LAYOUT FAILED for " + String (nCh) + " ch, sidechain " + String (nSc)); return 5; }
    }
    const int nBuf = nCh + nSc;   // main input channels first, then the sidechain bus

    if (loadStatePath.isNotEmpty())
    {
        MemoryBlock mb;
        if (! File (loadStatePath).loadFileAsData (mb)) { say ("cannot read " + loadStatePath); return 8; }
        inst->setStateInformation (mb.getData(), (int) mb.getSize());
        say ("state loaded: " + String ((int) mb.getSize()) + " bytes");
        for (auto* p : inst->getParameters())
            say ("  loaded " + p->getName (100) + " = " + p->getCurrentValueAsText() + " | " + String (p->getValue(), 6));
    }

    auto setParam = [&] (const String& name, const String& v)
    {
        // "Name=@0.123" sets the normalised value directly (format independent, used by CI),
        // "Name=Value" goes through the plug-in's own text parser
        for (auto* p : inst->getParameters())
            if (p->getName (100) == name)
            {
                p->setValueNotifyingHost (v.startsWithChar ('@') ? v.substring (1).getFloatValue() : p->getValueForText (v));
                return p;
            }
        return (AudioProcessorParameter*) nullptr;
    };

    say ("parameters: " + String (inst->getParameters().size()));
    for (auto* p : inst->getParameters())
    {
        const String name = p->getName (100);
        if (params.containsKey (name))
        {
            setParam (name, params[name]);
            say ("  set " + name + " -> " + p->getCurrentValueAsText());
        }
    }
    {
        // a value text that ends in the unit, and the unit once more as the parameter's label (VST3: the units field)
        int twice = 0;
        String which;
        for (auto* p : inst->getParameters())
        {
            const auto label = p->getLabel().trim();
            if (label.isNotEmpty() && p->getCurrentValueAsText().trimEnd().endsWith (label))
            {
                ++twice;
                which << " " << p->getName (100) << " (" << p->getCurrentValueAsText() << " + " << label << ")";
            }
        }
        say ("units reported twice: " + String (twice) + which);
    }

    inst->setNonRealtime (true);
    inst->prepareToPlay (sr, block);
    {
        // VST3 parameter changes reach the processor with the next process call:
        // run one silent block, then prepare again so processing starts from the final settings.
        // (releaseResources() first: JUCE's VST3 hosting ignores a prepareToPlay() with the same rate and block
        // size while the plug-in is active, and the render would start after one block of silence, which shifts
        // the 256-sample steps of Auto Gain by a different amount for every block size.)
        AudioBuffer<float> silent (nBuf, block);
        silent.clear();
        MidiBuffer m;
        inst->processBlock (silent, m);
        inst->releaseResources();
        inst->prepareToPlay (sr, block);
    }
    say ("tail: " + String (inst->getTailLengthSeconds(), 3) + " s");
    say ("latency: " + String (inst->getLatencySamples()) + " samples @ " + String (sr) + " Hz, "
         + String (nCh) + " ch, block " + String (block) + (randomBlocks ? " (random sizes)" : "")
         + (nSc > 0 ? ", sidechain " + String (nSc) + " ch" : String()));

    AudioBuffer<float> out (nCh, len), buf (nBuf, block);
    MidiBuffer midi;
    std::mt19937 rng (1234);
    AudioProcessorParameter* qParam = nullptr;
    for (auto* p : inst->getParameters())
        if (p->getName (100) == "Q")
            qParam = p;
    int blockCount = 0, qChanges = 0;
    const double t0 = Time::getMillisecondCounterHiRes();
    for (int pass = 0; pass < (resetTest ? 2 : 1); ++pass)
    {
    if (pass == 1)
    {
        if (auto* au = inst->getAudioUnitClient())
        {
            // the Audio Unit instance's reset() would be AudioProcessor::reset(), which does nothing
            const int err = hanamiHostResetAudioUnit (au->getAudioUnitHandle());
            say (err == 0 ? String ("AudioUnitReset() called after the first pass")
                          : "AudioUnitReset() failed: error " + String (err));
        }
        else
        {
            // JUCE's VST3 hosting: setProcessing (false) (the plug-in's reset()), setActive (false / true)
            // (releaseResources(), prepareToPlay()), setProcessing (true)
            inst->reset();
            say ("reset() called after the first pass");
        }
    }
    rng.seed (1234);
    for (int pos = 0; pos < len;)
    {
        for (auto& t : timed)
            if (! t.done && pos >= t.pos)
            {
                t.done = true;
                if (setParam (t.name, t.value) == nullptr) { say ("no parameter named " + t.name); return 9; }
            }
        if (stressQ && qParam != nullptr && (blockCount++ % 7) == 0)
        {
            // hammer the background kernel rebuild while audio keeps running
            qParam->setValueNotifyingHost ((float) (rng() % 1001) / 1000.0f);
            ++qChanges;
            if ((qChanges % 5) == 0)
                Thread::sleep (1);
        }
        int n = randomBlocks ? (int) (rng() % (uint32) block) + 1 : block;
        n = jmin (n, len - pos);
        buf.setSize (nBuf, n, false, false, true);
        for (int c = 0; c < nCh; ++c)
            buf.copyFrom (c, 0, in, c, pos, n);
        for (int c = 0; c < nSc; ++c)
            buf.copyFrom (nCh + c, 0, scIn, c, pos, n);
        inst->processBlock (buf, midi);
        for (int c = 0; c < nCh; ++c)
            out.copyFrom (c, pos, buf, c, 0, n);
        pos += n;
    }
    }
    const double ms = Time::getMillisecondCounterHiRes() - t0;
    for (auto& t : timed)
        if (! t.done) { say ("--at " + String (t.pos) + " is past the end of the input"); return 9; }
    say ("processed " + String (len / sr, 2) + " s in " + String (ms, 1) + " ms  (" + String (len / sr * 1000.0 / ms, 1)
         + "x realtime)" + (stressQ ? ", Q changed " + String (qChanges) + " times" : String()));
    int nonFinite = 0;
    float peakIn = 0.0f, peakOut = 0.0f;
    for (int c = 0; c < nCh; ++c)
    {
        for (int i = 0; i < len; ++i)
        {
            const float v = out.getSample (c, i);
            if (! std::isfinite (v)) ++nonFinite;
            else peakOut = jmax (peakOut, std::abs (v));
            peakIn = jmax (peakIn, std::abs (in.getSample (c, i)));
        }
    }
    say ("check: non-finite samples " + String (nonFinite) + ", peak in " + String (Decibels::gainToDecibels (peakIn), 2)
         + " dBFS, peak out " + String (Decibels::gainToDecibels (peakOut), 2) + " dBFS");

    File outFile (outPath);
    outFile.deleteFile();
    auto fileStream = std::make_unique<FileOutputStream> (outFile);
    if (! fileStream->openedOk()) { say ("cannot write " + outPath); return 6; }
    std::unique_ptr<OutputStream> os = std::move (fileStream);
    WavAudioFormat wav;
    auto writer = wav.createWriterFor (os, AudioFormatWriterOptions{}.withSampleRate (sr)
                                                                     .withNumChannels (nCh)
                                                                     .withBitsPerSample (32)
                                                                     .withSampleFormat (AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr) { say ("cannot write " + outPath); return 6; }
    const bool written = writer->writeFromAudioSampleBuffer (out, 0, len);
    writer.reset();
    if (! written) { say ("cannot write " + outPath); return 6; }

    if (args.contains ("--editor"))
    {
        // open the plug-in's own editor inside a host window placed off-screen, keep audio running, then close
        if (auto* ed = inst->createEditorIfNeeded())
        {
            auto* win = new DocumentWindow ("Hanami editor test", Colours::black, 0);
            win->setUsingNativeTitleBar (true);
            win->setContentOwned (ed, true);
            win->setTopLeftPosition (-6000, -6000);
            win->setVisible (true);
            AudioBuffer<float> b2 (nBuf, block);
            MidiBuffer m2;
            const double tEnd = Time::getMillisecondCounterHiRes() + 1500.0;
            int pos2 = 0;
            while (Time::getMillisecondCounterHiRes() < tEnd)
            {
                for (int c = 0; c < nCh; ++c)
                    b2.copyFrom (c, 0, in, c, pos2, block);
                for (int c = 0; c < nSc; ++c)
                    b2.copyFrom (nCh + c, 0, scIn, c, pos2, block);
                inst->processBlock (b2, m2);
                pos2 = (pos2 + block) % jmax (1, len - block);
                MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
            say ("editor: opened " + String (ed->getWidth()) + "x" + String (ed->getHeight()) + ", ran 1.5 s with audio, closing");
            delete win;
            MessageManager::getInstance()->runDispatchLoopUntil (100);
            say ("editor: closed OK");
        }
        else
        {
            say ("editor: createEditorIfNeeded returned null");
        }
    }

    if (saveStatePath.isNotEmpty())
    {
        MemoryBlock mb;
        inst->getStateInformation (mb);
        if (! File (saveStatePath).replaceWithData (mb.getData(), mb.getSize())) { say ("cannot write " + saveStatePath); return 10; }
        say ("state saved: " + String ((int) mb.getSize()) + " bytes");
    }

    if (stateTest)
    {
        MemoryBlock mb;
        inst->getStateInformation (mb);
        auto inst2 = pfm.createPluginInstance (*types[0], sr, block, err);
        if (inst2 == nullptr) { say ("CREATE #2 FAILED: " + err); return 7; }
        inst2->setStateInformation (mb.getData(), (int) mb.getSize());
        int mism = 0;
        const auto& pa = inst->getParameters();
        const auto& pb = inst2->getParameters();
        for (int i = 0; i < jmin (pa.size(), pb.size()); ++i)
        {
            say ("  reloaded " + pb[i]->getName (100) + " = " + pb[i]->getCurrentValueAsText());
            if (pa[i]->getName (100) == "Listen")   // a monitoring switch: deliberately not part of the state
                continue;
            if (std::abs (pa[i]->getValue() - pb[i]->getValue()) > 1e-6f)
            {
                ++mism;
                say ("  state mismatch: " + pa[i]->getName (100) + " " + pa[i]->getCurrentValueAsText()
                     + " vs " + pb[i]->getCurrentValueAsText());
            }
        }
        say ("state round trip: " + String (pa.size()) + " params, " + String (mism) + " mismatches, "
             + String ((int) mb.getSize()) + " bytes");
    }

    inst->releaseResources();
    return 0;
}
