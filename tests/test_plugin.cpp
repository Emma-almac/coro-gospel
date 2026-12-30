// Prueba del plugin completo sin DAW: carga tomas, importa y graba MIDI, crea el coro y captura la ventana.
#include "../Source/Plugin.cpp"
static int fails = 0;
static void check(bool c, const char* m) { printf("%s %s\n", c ? "OK   " : "FALLA", m); fails += !c; }
struct FakeHead : juce::AudioPlayHead {
    bool on = false;
    juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setIsPlaying(on); return p; }
};
static juce::File writeTone(const juce::File& dir, const char* name, double rate, double hz)
{
    juce::AudioBuffer<float> b(1, int(rate * 2)); double ph = 0;
    for (int i = 0; i < b.getNumSamples(); ++i) { ph += 2*choir::kPi*hz/rate; b.setSample(0, i, float(0.3*std::sin(ph)+0.15*std::sin(2*ph)+0.1*std::sin(3*ph))); }
    auto f = dir.getChildFile(name); f.deleteFile();
    std::unique_ptr<juce::OutputStream> s(f.createOutputStream()); juce::WavAudioFormat w;
    auto wr = w.createWriterFor(s, juce::AudioFormatWriterOptions{}.withSampleRate(rate).withNumChannels(1).withBitsPerSample(16));
    wr->writeFromAudioSampleBuffer(b, 0, b.getNumSamples()); return f;
}
static void wait(ChoirProcessor& p) { while (p.busy()) juce::Thread::sleep(20); }

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("coro_test"); dir.createDirectory();
    ChoirProcessor p; p.prepareToPlay(44100, 512); juce::String e;
    check(!p.createChoir(), "sin toma no crea coro");
    check(p.loadTake(-1, writeTone(dir, "principal.wav", 44100, 220), e), "carga toma 44.1 kHz");
    check(p.loadTake(choir::Tenor, writeTone(dir, "tenor.wav", 48000, 165), e), "carga toma de tenor 48 kHz");
    check(!p.loadTake(-1, dir.getChildFile("noexiste.wav"), e) && e.isNotEmpty(), "archivo invalido da mensaje");

    juce::MidiFile mf; mf.setTicksPerQuarterNote(480); juce::MidiMessageSequence seq;
    for (int n : { 72, 67, 64, 48 }) { seq.addEvent(juce::MidiMessage::noteOn(1, n, 0.8f), 0); seq.addEvent(juce::MidiMessage::noteOff(1, n), 960); }
    mf.addTrack(seq); auto mid = dir.getChildFile("coro.mid"); mid.deleteFile();
    { juce::FileOutputStream o(mid); mf.writeTo(o); }
    check(p.loadMidi(mid, e) && p.noteCount(0) == 1 && p.noteCount(3) == 1, "importa MIDI y reparte 4 voces");

    p.clearNotes(); FakeHead head; p.setPlayHead(&head); p.toggleRecord();
    juce::AudioBuffer<float> buf(2, 512); buf.clear();
    auto block = [&](std::initializer_list<juce::MidiMessage> ms) { juce::MidiBuffer mb; for (auto& m : ms) mb.addEvent(m, 0); p.processBlock(buf, mb); };
    block({}); check(p.recordState() == ChoirProcessor::Armed, "espera Play");
    head.on = true; block({ juce::MidiMessage::noteOn(1, 72, 0.8f), juce::MidiMessage::noteOn(2, 65, 0.8f) });
    for (int i = 0; i < 80; ++i) block({});
    block({ juce::MidiMessage::noteOff(1, 72) }); head.on = false; block({});
    check(p.recordState() == ChoirProcessor::Finished, "termina al parar el DAW");
    printf("      %s\n", p.finishRecording().toRawUTF8());
    check(p.noteCount(0) == 1 && p.noteCount(1) == 1 && p.noteCount(2) == 0, "canales MIDI 1 y 2 = soprano y alto");

    check(p.createChoir(), "crea coro"); wait(p);
    check(!p.renderFailed() && p.mixFile().getSize() > 100000 && p.stemPaths().size() == 4, "guarda la mezcla y 4 pistas");
    for (auto& f : p.stemPaths()) printf("      %s\n", juce::File(f).getFileName().toRawUTF8());
    p.togglePlay(2); for (int i = 0; i < 20; ++i) { buf.clear(); block({}); }
    check(p.playingSource() == 2 && buf.getMagnitude(0, 512) > 0.0005f, "escucha una seccion sola");
    p.togglePlay(2); buf.clear(); block({}); check(buf.getMagnitude(0, 512) == 0.f, "se detiene");
    p.togglePlay(0); buf.clear(); for (int i = 0; i < 20; ++i) { buf.clear(); block({}); }
    check(buf.getMagnitude(0, 512) > 0.001f, "Escuchar produce audio");
    juce::MemoryBlock st; p.params.getParameter("volA")->setValueNotifyingHost(0.2f); p.getStateInformation(st);
    ChoirProcessor q; q.setStateInformation(st.getData(), int(st.getSize()));
    check(std::abs(q.params.getRawParameterValue("volA")->load() - 0.25f) < 0.01f, "el proyecto recuerda los controles");
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
        juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
        auto img = ed->createComponentSnapshot(ed->getLocalBounds());
        juce::File out(argc > 1 ? juce::String(argv[1]) : dir.getChildFile("ui.png").getFullPathName()); out.deleteFile();
        juce::FileOutputStream o(out); juce::PNGImageFormat().writeImageToStream(img, o);
        check(img.isValid(), "la ventana se dibuja");
    }
    p.params.getParameter("muteS")->setValueNotifyingHost(1.f); const auto first = p.mixFile(); p.createChoir(); wait(p);
    check(!p.hasStem(0) && p.stemPaths().size() == 3 && p.mixFile() != first && first.existsAsFile(), "mute quita la pista y no pisa el coro anterior");
    first.getParentDirectory().deleteRecursively(); p.mixFile().getParentDirectory().deleteRecursively();
    printf("fallas: %d\n", fails); return fails;
}
