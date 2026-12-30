#include <juce_audio_utils/juce_audio_utils.h>
#include "ChoirEngine.h"

static constexpr double kRate = 48000.0;     // todo se procesa a 48 kHz
static const char* const kLevelIds[] = { "volS", "volA", "volT", "volB" };
static const char* const kMuteIds[]  = { "muteS", "muteA", "muteT", "muteB" };
static juce::String sectionName(int s)
{
    static const char* const n[] = { "Soprano", "Alto", "Tenor", "Bar\xc3\xadtono" };
    return juce::String::fromUTF8(n[s]);
}

static const char* const kStemFiles[] = { "Soprano", "Alto", "Tenor", "Baritono", "Voz original" };

class ChoirProcessor : public juce::AudioProcessor, private juce::Thread
{
public:
    juce::AudioProcessorValueTreeState params;

    ChoirProcessor()
        : AudioProcessor(BusesProperties().withInput("Entrada", juce::AudioChannelSet::stereo(), true)
                                          .withOutput("Salida", juce::AudioChannelSet::stereo(), true)),
          juce::Thread("render coro"), params(*this, nullptr, "CoroGospel", layout()), events(kMaxEvents) {}
    ~ChoirProcessor() override { stopThread(10000); }

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout l;
        auto id = [](const char* s) { return ParameterID{ s, 1 }; };
        l.add(std::make_unique<AudioParameterChoice>(id("key"), "Tonalidad",
              StringArray{"Do","Do#","Re","Re#","Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"}, 0));
        l.add(std::make_unique<AudioParameterChoice>(id("mode"), "Modo", StringArray{"Mayor","Menor"}, 0));
        l.add(std::make_unique<AudioParameterChoice>(id("harm"), "Arreglo",
              StringArray{ String::fromUTF8("Armon\xc3\xad" "a por secciones"), String::fromUTF8("Todos la melod\xc3\xad" "a") }, 0));
        l.add(std::make_unique<AudioParameterInt>(id("voices"), "Voces por seccion", 1, 8, 4));
        auto pct = [&](const char* i, const String& n, float def, float top = 1.f) {
            l.add(std::make_unique<AudioParameterFloat>(id(i), n, NormalisableRange<float>(0.f, top, 0.01f), def)); };
        l.add(std::make_unique<AudioParameterChoice>(id("amb"), "Ambiente",
              StringArray{"Cercano","Sala brillante","Sala oscura"}, 1));
        l.add(std::make_unique<AudioParameterFloat>(id("bright"), "Brillo", NormalisableRange<float>(0.f, 8.f, 0.1f), 2.f, "dB"));
        l.add(std::make_unique<AudioParameterFloat>(id("lowcut"), "Corte graves", NormalisableRange<float>(20.f, 400.f, 1.f, 0.6f), 90.f, "Hz"));
        pct("human", "Humanizar", 0.5f); pct("width", "Amplitud", 0.8f);
        pct("room", "Reverb", 0.3f);    pct("lead", "Voz original", 0.f);
        for (int s = 0; s < choir::NumSections; ++s) {
            pct(kLevelIds[s], "Volumen " + sectionName(s), 1.f, 1.25f);
            l.add(std::make_unique<AudioParameterBool>(id(kMuteIds[s]), "Mute " + sectionName(s), false));
        }
        return l;
    }

    // ----- tomas: slot -1 = principal, 0..3 = secciones -----
    bool loadTake(int slot, const juce::File& file, juce::String& error)
    {
        if (isThreadRunning()) { error = "Espera a que termine el coro."; return false; }
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(file));
        if (r == nullptr) { error = "No pude leer ese archivo. Usa WAV, AIFF o FLAC."; return false; }
        if (r->lengthInSamples < 1000 || r->lengthInSamples > juce::int64(r->sampleRate * 300))
        { error = "La toma debe durar menos de 5 minutos."; return false; }
        const int n = int(r->lengthInSamples), pad = 256;
        juce::AudioBuffer<float> tmp(int(r->numChannels), n), mono(1, n + pad);
        r->read(&tmp, 0, n, 0, true, true);
        mono.clear();
        for (int c = 0; c < tmp.getNumChannels(); ++c)
            mono.addFrom(0, 0, tmp, c, 0, n, 1.f / float(tmp.getNumChannels()));
        auto& dst = slot < 0 ? lead : sections[slot].take;
        if (juce::approximatelyEqual(r->sampleRate, kRate))
            dst.assign(mono.getReadPointer(0), mono.getReadPointer(0) + n);
        else {
            const double ratio = r->sampleRate / kRate;
            const int outN = int(double(n) / ratio);
            dst.assign(size_t(outN), 0.f);
            juce::WindowedSincInterpolator interp;
            interp.process(ratio, mono.getReadPointer(0), dst.data(), outN);
            // compensa el retardo del filtro para que las tomas sigan alineadas
            const int lag = int(std::lround(double(interp.getBaseLatency()) / ratio));
            if (lag > 0 && lag < outN) { dst.erase(dst.begin(), dst.begin() + lag); dst.resize(size_t(outN), 0.f); }
        }
        names[slot + 1] = file.getFileName();
        setResult(nullptr, {}, {}, 0);
        return true;
    }
    void clearTake(int s) { if (!isThreadRunning()) { sections[s].take.clear(); names[s + 1].clear(); } }
    juce::String takeName(int slot) const { return names[slot + 1]; }

    // ----- MIDI -----
    bool loadMidi(const juce::File& file, juce::String& message)
    {
        if (isThreadRunning()) { message = "Espera a que termine el coro."; return false; }
        juce::FileInputStream in(file); juce::MidiFile mf;
        if (!in.openedOk() || !mf.readFrom(in)) { message = "No pude leer ese archivo MIDI."; return false; }
        mf.convertTimestampTicksToSeconds();
        std::vector<std::vector<Raw>> tracks;
        for (int t = 0; t < mf.getNumTracks(); ++t) {
            juce::MidiMessageSequence seq(*mf.getTrack(t)); seq.updateMatchedPairs();
            std::vector<Raw> notes;
            for (auto* e : seq)
                if (e->message.isNoteOn()) {
                    const double st = e->message.getTimeStamp();
                    const double en = e->noteOffObject != nullptr ? e->noteOffObject->message.getTimeStamp() : st + 0.5;
                    notes.push_back({ { st, en, e->message.getNoteNumber() }, e->message.getChannel() });
                }
            if (!notes.empty()) tracks.push_back(std::move(notes));
        }
        if (tracks.empty()) { message = "Ese MIDI no tiene notas."; return false; }
        if (tracks.size() > 1) {                       // una pista por sección, en orden S-A-T-B
            clearNotes();
            for (size_t t = 0; t < tracks.size() && t < choir::NumSections; ++t)
                for (auto& r : tracks[t]) sections[t].notes.push_back(r.note);
        } else assign(tracks[0]);
        message = "MIDI cargado: " + describeNotes();
        return true;
    }
    void clearNotes() { if (!isThreadRunning()) for (auto& s : sections) s.notes.clear(); }
    int noteCount(int s) const { return int(sections[s].notes.size()); }

    // Graba notas mientras el DAW reproduce. El segundo 0 es el momento en que arranca la reproducción.
    enum RecState { Idle, Armed, Recording, Finished };
    void toggleRecord()
    {
        if (isThreadRunning()) return;
        const int s = recState.load();
        if (s == Idle) { eventCount = 0; recState = Armed; }
        else if (s == Armed) recState = Idle;
        else recState = Finished;
    }
    int recordState() const { return recState.load(); }
    // Lo llama la interfaz: convierte lo grabado en notas
    juce::String finishRecording()
    {
        const int n = eventCount.load();
        const double end = recordedSeconds.load();
        std::vector<Raw> notes; std::vector<Raw> open;
        for (int i = 0; i < n; ++i) {
            const auto e = events[size_t(i)];
            for (size_t k = 0; k < open.size(); ++k)
                if (open[k].note.pitch == e.pitch && open[k].channel == e.channel) {
                    open[k].note.end = e.time; notes.push_back(open[k]);
                    open.erase(open.begin() + long(k)); break;
                }
            if (e.on) open.push_back({ { e.time, e.time, e.pitch }, e.channel });
        }
        for (auto& o : open) { o.note.end = end; notes.push_back(o); }
        recState = Idle;
        if (notes.empty()) return juce::String::fromUTF8("No lleg\xc3\xb3 ninguna nota MIDI al plugin.");
        assign(notes);
        return "MIDI grabado: " + describeNotes();
    }

    // ----- render -----
    bool createChoir()
    {
        if (isThreadRunning()) return false;
        bool any = !lead.empty();
        for (auto& s : sections) any |= !s.take.empty();
        if (!any) return false;
        auto v = [this](const char* i) { return params.getRawParameterValue(i)->load(); };
        settings.key = int(v("key")); settings.minorKey = v("mode") > 0.5f;
        settings.harmony = v("harm") < 0.5f; settings.voices = int(v("voices"));
        settings.humanize = v("human"); settings.width = v("width");
        settings.room = v("room"); settings.leadLevel = v("lead");
        settings.ambience = int(v("amb")); settings.brightDb = v("bright"); settings.lowCutHz = v("lowcut");
        for (int s = 0; s < choir::NumSections; ++s)
            sections[s].level = v(kMuteIds[s]) > 0.5f ? 0.f : v(kLevelIds[s]);
        progress = 0.0; failed = false;
        startThread();
        return true;
    }
    bool busy() const { return isThreadRunning(); }
    double getProgress() const { return progress.load(); }
    bool renderFailed() const { return failed.load(); }
    juce::File mixFile() const { const juce::ScopedLock l(fileLock); return mixPath; }
    juce::StringArray stemPaths() const { const juce::ScopedLock l(fileLock); return stems; }
    bool hasStem(int s) const { return (stemMask.load() >> s) & 1; }

    // source: 0 = mezcla, 1..4 = sección. Pulsar de nuevo la misma fuente la detiene.
    void togglePlay(int source)
    {
        const juce::SpinLock::ScopedLockType l(lock);
        if (result == nullptr) return;
        playPos = 0; playing = playing.load() == source ? -1 : source;
    }
    int playingSource() const { return playing.load(); }

    // ----- audio -----
    void prepareToPlay(double sr, int) override { hostRate = sr; }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        return b.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && b.getMainInputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock(juce::AudioBuffer<float>& out, juce::MidiBuffer& midi) override
    {
        captureMidi(midi, out.getNumSamples());
        midi.clear();
        // El audio del canal pasa intacto; la vista previa se suma encima.
        const int source = playing.load();
        if (source < 0) return;
        const juce::SpinLock::ScopedTryLockType l(lock);
        if (!l.isLocked() || result == nullptr) return;
        const auto& src = source == 0 ? result->mix : result->stem[source - 1];
        const double step = kRate / hostRate;
        for (int i = 0; i < out.getNumSamples(); ++i) {
            const int k = int(playPos);
            if (size_t(k) + 1 >= src.left.size()) { playing = -1; break; }
            const float fr = float(playPos - k);
            for (int c = 0; c < out.getNumChannels(); ++c) {
                const float* s = (c == 0 ? src.left : src.right).data();
                out.addSample(c, i, s[k] + fr * (s[k+1] - s[k]));
            }
            playPos += step;
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Coro Gospel"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& d) override
    {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary(*xml, d);
    }
    void setStateInformation(const void* d, int n) override
    {
        if (auto xml = getXmlFromBinary(d, n))
            if (xml->hasTagName(params.state.getType())) params.replaceState(juce::ValueTree::fromXml(*xml));
    }

private:
    struct Raw { choir::Note note; int channel; };
    struct Event { double time; int pitch, channel; bool on; };
    static constexpr int kMaxEvents = 20000;

    // Canales MIDI 1-4 = S-A-T-B. Si todo llega por un solo canal, se reparte de agudo a grave.
    void assign(const std::vector<Raw>& notes)
    {
        clearNotes();
        bool several = false;
        for (auto& r : notes) several |= r.channel != notes.front().channel;
        if (several) {
            for (auto& r : notes) if (r.channel >= 1 && r.channel <= choir::NumSections) sections[r.channel - 1].notes.push_back(r.note);
            return;
        }
        std::vector<choir::Note> all; std::vector<choir::Note> parts[choir::NumSections];
        for (auto& r : notes) all.push_back(r.note);
        choir::splitChords(all, parts);
        for (int s = 0; s < choir::NumSections; ++s) sections[s].notes = parts[s];
    }
    juce::String describeNotes() const
    {
        juce::StringArray a;
        for (int s = 0; s < choir::NumSections; ++s)
            if (noteCount(s) > 0) a.add(sectionName(s) + " " + juce::String(noteCount(s)));
        return a.joinIntoString(", ") + " notas";
    }
    void captureMidi(const juce::MidiBuffer& midi, int numSamples)
    {
        int s = recState.load();
        if (s != Armed && s != Recording) return;
        bool hostPlaying = false;
        if (auto* ph = getPlayHead()) if (auto pos = ph->getPosition()) hostPlaying = pos->getIsPlaying();
        if (s == Armed) {
            if (!hostPlaying) return;
            recSamples = 0; recState = s = Recording;
        } else if (!hostPlaying) { recState = Finished; return; }
        for (const auto m : midi) {
            const auto msg = m.getMessage();
            if (!msg.isNoteOnOrOff()) continue;
            const int n = eventCount.load();
            if (n >= kMaxEvents) break;
            events[size_t(n)] = { double(recSamples + m.samplePosition) / hostRate, msg.getNoteNumber(), msg.getChannel(), msg.isNoteOn() };
            eventCount = n + 1;
        }
        recSamples += numSamples;
        recordedSeconds = double(recSamples) / hostRate;
    }

    void run() override
    {
        auto made = std::make_unique<choir::Choir>(choir::render(lead, sections, kRate, settings,
            [this](float p) { progress = p * 0.95f; return !threadShouldExit(); }));
        if (made->mix.left.empty()) { failed = !threadShouldExit(); return; }

        // Cada coro queda en su propia carpeta: Documentos/Coro Gospel/<toma> - coro
        auto root = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Coro Gospel");
        root.createDirectory();
        juce::String base = "secciones";
        if (names[0].isNotEmpty()) base = names[0].upToLastOccurrenceOf(".", false, false);
        auto dir = root.getNonexistentChildFile(base + " - coro", "");
        bool ok = dir.createDirectory().wasOk();
        const auto mixTo = dir.getChildFile("Mezcla.wav");
        ok = ok && writeWav(mixTo, made->mix);
        juce::StringArray written; int mask = 0;
        for (int t = 0; ok && t <= choir::NumSections; ++t) {
            if (made->stem[t].left.empty()) continue;
            const auto f = dir.getChildFile(juce::String(kStemFiles[t]) + ".wav");
            ok = writeWav(f, made->stem[t]);
            if (ok) { written.add(f.getFullPathName()); mask |= 1 << t; }
        }
        failed = !ok;
        setResult(std::move(made), ok ? mixTo : juce::File(), written, mask);
        progress = 1.0;
    }
    static bool writeWav(const juce::File& f, const choir::Stereo& a)
    {
        std::unique_ptr<juce::OutputStream> stream(f.createOutputStream());
        if (stream == nullptr) return false;
        juce::WavAudioFormat wav;
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}
            .withSampleRate(kRate).withNumChannels(2).withBitsPerSample(24));
        const float* const ch[] = { a.left.data(), a.right.data() };
        return writer != nullptr && writer->writeFromFloatArrays(ch, 2, int(a.left.size()));
    }
    void setResult(std::unique_ptr<choir::Choir> a, const juce::File& mix, const juce::StringArray& paths, int mask)
    {
        { const juce::SpinLock::ScopedLockType l(lock); playing = -1; playPos = 0; result.swap(a); }
        stemMask = mask;
        const juce::ScopedLock l(fileLock); mixPath = mix; stems = paths;
    }   // el audio anterior se libera aquí, fuera del candado

    std::vector<float> lead;
    choir::SectionInput sections[choir::NumSections];
    juce::String names[choir::NumSections + 1];
    std::atomic<double> hostRate { 44100.0 };
    juce::File mixPath; juce::StringArray stems;
    choir::Settings settings;
    std::unique_ptr<choir::Choir> result;
    juce::SpinLock lock; juce::CriticalSection fileLock;
    std::atomic<bool> failed { false };
    std::atomic<int> playing { -1 }, stemMask { 0 };
    std::atomic<double> progress { 0.0 }, recordedSeconds { 0.0 };
    double playPos = 0;
    std::vector<Event> events; std::atomic<int> eventCount { 0 }, recState { Idle };
    juce::int64 recSamples = 0;
};

// ================= Interfaz =================
class ChoirEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget,
                    public juce::DragAndDropContainer, private juce::Timer
{
    using APVTS = juce::AudioProcessorValueTreeState;
    struct DragBox : juce::Label {
        std::function<void()> onDrag; bool started = false;
        void mouseDown(const juce::MouseEvent&) override { started = false; }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (!started && e.getDistanceFromDragStart() > 6) { started = true; if (onDrag) onDrag(); } }
    };
    struct Row {
        DragBox name; juce::Label source; juce::Slider level;
        juce::TextButton load { "Cargar toma" }, clear { "X" }, mute { "Mute" }, play;
        std::unique_ptr<APVTS::SliderAttachment> levelAtt; std::unique_ptr<APVTS::ButtonAttachment> muteAtt;
    };
public:
    explicit ChoirEditor(ChoirProcessor& p) : AudioProcessorEditor(p), proc(p), bar(barValue)
    {
        const juce::Colour gold(0xffd8a84e);
        const char* const ids[] = {"key","mode","harm","amb"}; const char* const labels[] = {"Tonalidad","Modo","Arreglo","Ambiente"};
        for (int i = 0; i < 4; ++i) {
            auto* c = dynamic_cast<juce::AudioParameterChoice*>(proc.params.getParameter(ids[i]));
            combos[i].addItemList(c->choices, 1); addAndMakeVisible(combos[i]);
            comboAtt[i] = std::make_unique<APVTS::ComboBoxAttachment>(proc.params, ids[i], combos[i]);
            comboLabels[i].setText(labels[i], juce::dontSendNotification); addAndMakeVisible(comboLabels[i]);
        }
        const char* const sids[] = {"voices","human","width","room","bright","lowcut","lead"};
        const juce::String snames[] = { juce::String::fromUTF8("Voces x secci\xc3\xb3n"), "Humanizar","Amplitud","Reverb","Brillo","Corte graves","Voz original"};
        for (int i = 0; i < kKnobs; ++i) {
            knobs[i].setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            knobs[i].setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
            knobs[i].setColour(juce::Slider::rotarySliderFillColourId, gold); addAndMakeVisible(knobs[i]);
            knobAtt[i] = std::make_unique<APVTS::SliderAttachment>(proc.params, sids[i], knobs[i]);
            knobLabels[i].setText(snames[i], juce::dontSendNotification);
            knobLabels[i].setJustificationType(juce::Justification::centred); addAndMakeVisible(knobLabels[i]);
        }
        for (int s = 0; s < choir::NumSections; ++s) {
            auto& r = rows[s];
            r.name.setText(sectionName(s), juce::dontSendNotification);
            r.name.setFont(juce::FontOptions(16.f, juce::Font::bold)); r.name.setColour(juce::Label::textColourId, gold);
            r.source.setMinimumHorizontalScale(0.7f);
            r.level.setSliderStyle(juce::Slider::LinearHorizontal);
            r.level.setTextBoxStyle(juce::Slider::TextBoxRight, false, 44, 20);
            r.level.setColour(juce::Slider::trackColourId, gold);
            r.mute.setClickingTogglesState(true); r.mute.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xffa83a3a));
            r.levelAtt = std::make_unique<APVTS::SliderAttachment>(proc.params, kLevelIds[s], r.level);
            r.muteAtt = std::make_unique<APVTS::ButtonAttachment>(proc.params, kMuteIds[s], r.mute);
            r.load.onClick = [this, s] { choose(s); };
            r.play.onClick = [this, s] { proc.togglePlay(s + 1); };
            r.name.onDrag = [this, s] { if (proc.hasStem(s)) for (auto& f : proc.stemPaths())
                if (juce::File(f).getFileNameWithoutExtension() == kStemFiles[s]) performExternalDragDropOfFiles({ f }, false, this); };
            r.clear.onClick = [this, s] { proc.clearTake(s); };
            for (juce::Component* c : std::initializer_list<juce::Component*>{ &r.name, &r.source, &r.level, &r.load, &r.clear, &r.mute, &r.play })
                addAndMakeVisible(c);
        }
        for (auto* b : { &loadBtn, &createBtn, &playBtn, &midiBtn, &recBtn, &midiClearBtn }) addAndMakeVisible(*b);
        loadBtn.onClick = [this] { choose(-1); };
        midiBtn.onClick = [this] { choose(kMidi); };
        recBtn.onClick = [this] { proc.toggleRecord();
            if (proc.recordState() == ChoirProcessor::Armed) setStatus("Dale Play en FL desde donde empieza tu toma."); };
        midiClearBtn.onClick = [this] { proc.clearNotes(); setStatus(juce::String::fromUTF8("Notas borradas: vuelve la armon\xc3\xad" "a autom\xc3\xa1tica.")); };
        createBtn.setColour(juce::TextButton::buttonColourId, gold);
        createBtn.setColour(juce::TextButton::textColourOffId, juce::Colours::black);
        createBtn.onClick = [this] { setStatus(proc.createChoir() ? "Creando coro..." : "Primero carga una toma."); };
        playBtn.onClick = [this] { proc.togglePlay(0); };
        addAndMakeVisible(bar); addAndMakeVisible(status);
        status.setJustificationType(juce::Justification::centred);
        for (auto* d : { &dragMix, &dragStems }) {
            addAndMakeVisible(*d); d->setJustificationType(juce::Justification::centred);
            d->setColour(juce::Label::outlineColourId, gold);
        }
        dragMix.onDrag = [this] { auto f = proc.mixFile(); if (f.existsAsFile()) performExternalDragDropOfFiles({ f.getFullPathName() }, false, this); };
        dragStems.onDrag = [this] { auto f = proc.stemPaths(); if (!f.isEmpty()) performExternalDragDropOfFiles(f, false, this); };
        setStatus(juce::String::fromUTF8("Carga una toma de voz sola, o suelta un WAV sobre una secci\xc3\xb3n."));
        setSize(700, 620); startTimerHz(15); timerCallback();
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff17131f));
        g.setColour(juce::Colour(0xffd8a84e)); g.setFont(juce::FontOptions(26.0f, juce::Font::bold));
        g.drawText("CORO GOSPEL", 0, 8, getWidth(), 34, juce::Justification::centred);
        g.setColour(juce::Colour(0xff241e30));
        for (auto& b : rowBounds) g.fillRoundedRectangle(b.toFloat(), 6.f);
    }
    void resized() override
    {
        auto a = getLocalBounds().reduced(18); a.removeFromTop(32);
        loadBtn.setBounds(a.removeFromTop(32)); status.setBounds(a.removeFromTop(26));
        auto row = a.removeFromTop(48);
        const int widths[] = { 110, 110, 254, 190 };
        for (int i = 0; i < 4; ++i) { auto c = row.removeFromLeft(widths[i]).reduced(3, 0);
            comboLabels[i].setBounds(c.removeFromTop(20)); combos[i].setBounds(c.removeFromTop(26)); }
        a.removeFromTop(8);
        for (int s = 0; s < choir::NumSections; ++s) {
            rowBounds[s] = a.removeFromTop(42); a.removeFromTop(5);
            auto c = rowBounds[s].reduced(8, 7); auto& r = rows[s];
            r.name.setBounds(c.removeFromLeft(84));
            r.mute.setBounds(c.removeFromRight(52)); c.removeFromRight(6);
            r.clear.setBounds(c.removeFromRight(28)); c.removeFromRight(4);
            r.load.setBounds(c.removeFromRight(96)); c.removeFromRight(6);
            r.level.setBounds(c.removeFromRight(130)); c.removeFromRight(4);
            r.play.setBounds(c.removeFromRight(62)); c.removeFromRight(4); r.source.setBounds(c);
        }
        a.removeFromTop(3); auto m = a.removeFromTop(30);
        midiBtn.setBounds(m.removeFromLeft(216)); m.removeFromLeft(8);
        recBtn.setBounds(m.removeFromLeft(216)); m.removeFromLeft(8); midiClearBtn.setBounds(m);
        a.removeFromTop(8); auto kr = a.removeFromTop(96);
        for (int i = 0; i < kKnobs; ++i) { auto c = kr.removeFromLeft(664 / kKnobs);
            knobLabels[i].setBounds(c.removeFromTop(18)); knobs[i].setBounds(c); }
        a.removeFromTop(8); createBtn.setBounds(a.removeFromTop(38));
        a.removeFromTop(5); bar.setBounds(a.removeFromTop(14)); a.removeFromTop(6);
        auto last = a.removeFromTop(34); playBtn.setBounds(last.removeFromLeft(150));
        last.removeFromLeft(8); dragMix.setBounds(last.removeFromLeft(249)); last.removeFromLeft(8); dragStems.setBounds(last);
    }
    bool isInterestedInFileDrag(const juce::StringArray& f) override
    { return f.size() == 1 && juce::File(f[0]).hasFileExtension("wav;aif;aiff;flac;mid;midi"); }
    void filesDropped(const juce::StringArray& f, int x, int y) override
    {
        const juce::File file(f[0]);
        int slot = file.hasFileExtension("mid;midi") ? kMidi : -1;
        if (slot == -1) for (int s = 0; s < choir::NumSections; ++s) if (rowBounds[s].contains(x, y)) slot = s;
        load(slot, file);
    }

private:
    static constexpr int kMidi = 100, kKnobs = 7;
    void setStatus(const juce::String& s) { status.setText(s, juce::dontSendNotification); }
    void load(int slot, const juce::File& f)
    {
        juce::String e;
        if (slot == kMidi) { proc.loadMidi(f, e); setStatus(e); return; }
        if (!proc.loadTake(slot, f, e)) setStatus(e);
        else setStatus((slot < 0 ? juce::String("Toma principal") : sectionName(slot)) + ": " + f.getFileName());
    }
    void choose(int slot)
    {
        const bool midi = slot == kMidi;
        chooser = std::make_unique<juce::FileChooser>(midi ? "Elige un archivo MIDI" : "Elige una toma de voz", juce::File(),
                                                      midi ? "*.mid;*.midi" : "*.wav;*.aif;*.aiff;*.flac");
        juce::Component::SafePointer<ChoirEditor> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe, slot](const juce::FileChooser& c) { if (safe != nullptr && c.getResult().existsAsFile()) safe->load(slot, c.getResult()); });
    }
    void timerCallback() override
    {
        const bool busy = proc.busy(), ready = !busy && proc.mixFile().existsAsFile();
        const int src = proc.playingSource();
        if (!busy && proc.recordState() == ChoirProcessor::Finished) setStatus(proc.finishRecording());
        const int rec = proc.recordState();
        barValue = busy ? proc.getProgress() : (ready ? 1.0 : 0.0);
        const bool canEdit = !busy && rec == ChoirProcessor::Idle;
        for (auto* b : { &createBtn, &loadBtn, &midiBtn, &midiClearBtn }) b->setEnabled(canEdit);
        recBtn.setEnabled(!busy); playBtn.setEnabled(ready);
        recBtn.setButtonText(rec == ChoirProcessor::Armed ? "Esperando Play..." : rec == ChoirProcessor::Recording ? "Grabando (detener)" : "Grabar MIDI");
        playBtn.setButtonText(src == 0 ? "Detener" : "Escuchar mezcla");
        for (int s = 0; s < choir::NumSections; ++s) {
            rows[s].play.setEnabled(ready && proc.hasStem(s));
            rows[s].play.setButtonText(src == s + 1 ? "Parar" : juce::String::fromUTF8("O\xc3\xadr"));
            rows[s].name.setMouseCursor(ready && proc.hasStem(s) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
            auto t = proc.takeName(s); const bool own = t.isNotEmpty();
            if (!own) t = proc.noteCount(s) > 0 ? "Notas MIDI" : "Desde la toma principal";
            else if (proc.noteCount(s) > 0) t += " + MIDI";
            rows[s].source.setText(t, juce::dontSendNotification);
            rows[s].clear.setEnabled(own && canEdit); rows[s].load.setEnabled(canEdit);
        }
        dragMix.setText(ready ? "ARRASTRA LA MEZCLA" : "Mezcla", juce::dontSendNotification);
        dragStems.setText(ready ? "ARRASTRA LAS PISTAS" : "Pistas separadas", juce::dontSendNotification);
        if (wasBusy && !busy) setStatus(proc.renderFailed() ? "No se pudo crear o guardar el coro."
                                                           : juce::String::fromUTF8("Listo. Arrastra la mezcla, las pistas o el nombre de una secci\xc3\xb3n al Playlist."));
        wasBusy = busy;
    }
    ChoirProcessor& proc;
    juce::ComboBox combos[4]; juce::Label comboLabels[4], knobLabels[kKnobs], status; juce::Slider knobs[kKnobs];
    std::unique_ptr<APVTS::ComboBoxAttachment> comboAtt[4];
    std::unique_ptr<APVTS::SliderAttachment> knobAtt[kKnobs];
    Row rows[choir::NumSections]; juce::Rectangle<int> rowBounds[choir::NumSections];
    juce::TextButton loadBtn { "Cargar toma principal" }, createBtn { "CREAR CORO" }, playBtn { "Escuchar mezcla" },
                     midiBtn { "Cargar MIDI" }, recBtn { "Grabar MIDI" }, midiClearBtn { "Borrar notas" };
    double barValue = 0; bool wasBusy = false;
    juce::ProgressBar bar; DragBox dragMix, dragStems;
    std::unique_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* ChoirProcessor::createEditor() { return new ChoirEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ChoirProcessor(); }
