#include <juce_audio_utils/juce_audio_utils.h>
#include "ChoirEngine.h"

struct Audio { juce::AudioBuffer<float> buffer; double rate = 44100; };

class ChoirProcessor : public juce::AudioProcessor, private juce::Thread
{
public:
    juce::AudioProcessorValueTreeState params;

    ChoirProcessor()
        : AudioProcessor(BusesProperties().withInput("Entrada", juce::AudioChannelSet::stereo(), true)
                                          .withOutput("Salida", juce::AudioChannelSet::stereo(), true)),
          juce::Thread("render coro"), params(*this, nullptr, "CoroGospel", layout()) {}
    ~ChoirProcessor() override { stopThread(10000); }

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        using namespace juce;
        AudioProcessorValueTreeState::ParameterLayout l;
        auto id = [](const char* s) { return ParameterID{ s, 1 }; };
        l.add(std::make_unique<AudioParameterChoice>(id("key"), "Tonalidad",
              StringArray{"Do","Do#","Re","Re#","Mi","Fa","Fa#","Sol","Sol#","La","La#","Si"}, 0));
        l.add(std::make_unique<AudioParameterChoice>(id("mode"), "Modo", StringArray{"Mayor","Menor"}, 0));
        l.add(std::make_unique<AudioParameterChoice>(id("arr"), "Arreglo",
              StringArray{"Unisono","Tres voces","Gospel completo"}, 2));
        l.add(std::make_unique<AudioParameterInt>(id("voices"), "Voces", 4, 24, 12));
        auto pct = [&](const char* i, const char* n, float def) {
            l.add(std::make_unique<AudioParameterFloat>(id(i), n, NormalisableRange<float>(0.f, 1.f, 0.01f), def)); };
        pct("human", "Humanizar", 0.5f); pct("width", "Amplitud", 0.8f);
        pct("room", "Iglesia", 0.3f);    pct("lead", "Voz original", 0.35f);
        return l;
    }

    // ----- archivo -----
    bool loadTake(const juce::File& file, juce::String& error)
    {
        if (isThreadRunning()) { error = "Espera a que termine el render."; return false; }
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r(fm.createReaderFor(file));
        if (r == nullptr) { error = "No pude leer ese archivo. Usa WAV, AIFF o FLAC."; return false; }
        if (r->lengthInSamples < 1000 || r->lengthInSamples > juce::int64(r->sampleRate * 300))
        { error = "La toma debe durar entre un instante y 5 minutos."; return false; }
        const int n = int(r->lengthInSamples);
        juce::AudioBuffer<float> tmp(int(r->numChannels), n);
        r->read(&tmp, 0, n, 0, true, true);
        take.assign(size_t(n), 0.f);
        for (int c = 0; c < tmp.getNumChannels(); ++c)
            for (int i = 0; i < n; ++i) take[size_t(i)] += tmp.getSample(c, i) / float(tmp.getNumChannels());
        takeRate = r->sampleRate; takeFile = file;
        setResult(nullptr, {});
        return true;
    }

    // ----- render -----
    bool createChoir()
    {
        if (take.empty() || isThreadRunning()) return false;
        auto v = [this](const char* i) { return params.getRawParameterValue(i)->load(); };
        settings.key = int(v("key")); settings.minorKey = v("mode") > 0.5f;
        settings.arrangement = int(v("arr")); settings.voices = int(v("voices"));
        settings.humanize = v("human"); settings.width = v("width");
        settings.room = v("room"); settings.leadLevel = v("lead");
        progress = 0.0; failed = false;
        startThread();
        return true;
    }
    bool busy() const { return isThreadRunning(); }
    double getProgress() const { return progress.load(); }
    bool renderFailed() const { return failed.load(); }
    juce::String takeName() const { return takeFile.getFileName(); }
    juce::File exported() const { const juce::ScopedLock l(fileLock); return exportFile; }

    void togglePlay()
    {
        const juce::SpinLock::ScopedLockType l(lock);
        if (result == nullptr) return;
        playPos = 0; playing = !playing;
    }
    bool isPlaying() const { return playing.load(); }

    // ----- audio -----
    void prepareToPlay(double sr, int) override { hostRate = sr; }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        return b.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && b.getMainInputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock(juce::AudioBuffer<float>& out, juce::MidiBuffer&) override
    {
        // El audio del canal pasa intacto; la vista previa se suma encima.
        if (!playing) return;
        const juce::SpinLock::ScopedTryLockType l(lock);
        if (!l.isLocked() || result == nullptr) return;
        const auto& src = result->buffer;
        const double step = result->rate / hostRate;
        for (int i = 0; i < out.getNumSamples(); ++i) {
            const int k = int(playPos);
            if (k + 1 >= src.getNumSamples()) { playing = false; break; }
            const float fr = float(playPos - k);
            for (int c = 0; c < out.getNumChannels(); ++c) {
                const float* s = src.getReadPointer(juce::jmin(c, 1));
                out.addSample(c, i, s[k] + fr * (s[k+1] - s[k]));
            }
            playPos += step;
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Coro Gospel"; }
    bool acceptsMidi() const override { return false; }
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
    void run() override
    {
        auto s = choir::render(take, takeRate, settings,
            [this](float p) { progress = p; return !threadShouldExit(); });
        if (s.left.empty()) { failed = !threadShouldExit(); return; }
        auto a = std::make_unique<Audio>();
        const int n = int(s.left.size());
        a->rate = takeRate; a->buffer.setSize(2, n);
        a->buffer.copyFrom(0, 0, s.left.data(), n); a->buffer.copyFrom(1, 0, s.right.data(), n);

        // Cada render queda en un WAV nuevo en Documentos/Coro Gospel
        auto dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("Coro Gospel");
        dir.createDirectory();
        auto f = dir.getNonexistentChildFile(takeFile.getFileNameWithoutExtension() + " - coro", ".wav");
        bool written = false;
        {
            std::unique_ptr<juce::OutputStream> stream(f.createOutputStream());
            if (stream != nullptr) {
                juce::WavAudioFormat wav;
                auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}
                    .withSampleRate(takeRate).withNumChannels(2).withBitsPerSample(24));
                if (writer != nullptr) written = writer->writeFromAudioSampleBuffer(a->buffer, 0, n);
            }
        }
        failed = !written;
        setResult(std::move(a), written ? f : juce::File());
        progress = 1.0;
    }
    void setResult(std::unique_ptr<Audio> a, const juce::File& f)
    {
        { const juce::SpinLock::ScopedLockType l(lock); playing = false; playPos = 0; result.swap(a); }
        const juce::ScopedLock l(fileLock); exportFile = f;
    }   // el audio anterior se libera aquí, fuera del candado

    std::vector<float> take; double takeRate = 44100, hostRate = 44100;
    juce::File takeFile, exportFile;
    choir::Settings settings;
    std::unique_ptr<Audio> result;
    juce::SpinLock lock; juce::CriticalSection fileLock;
    std::atomic<bool> playing { false }, failed { false };
    std::atomic<double> progress { 0.0 };
    double playPos = 0;
};

// ================= Interfaz =================
class ChoirEditor : public juce::AudioProcessorEditor, public juce::FileDragAndDropTarget,
                    public juce::DragAndDropContainer, private juce::Timer
{
    struct DragBox : juce::Label {
        std::function<void()> onDrag; bool started = false;
        void mouseDown(const juce::MouseEvent&) override { started = false; }
        void mouseDrag(const juce::MouseEvent& e) override {
            if (!started && e.getDistanceFromDragStart() > 6) { started = true; if (onDrag) onDrag(); } }
    };
public:
    explicit ChoirEditor(ChoirProcessor& p) : AudioProcessorEditor(p), proc(p), bar(barValue)
    {
        const juce::String ids[] = {"key","mode","arr"}, names[] = {"Tonalidad","Modo","Arreglo"};
        for (int i = 0; i < 3; ++i) {
            auto* c = dynamic_cast<juce::AudioParameterChoice*>(proc.params.getParameter(ids[i]));
            combos[i].addItemList(c->choices, 1); addAndMakeVisible(combos[i]);
            comboAtt[i] = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(proc.params, ids[i], combos[i]);
            comboLabels[i].setText(names[i], juce::dontSendNotification); addAndMakeVisible(comboLabels[i]);
        }
        const juce::String sids[] = {"voices","human","width","room","lead"},
                           snames[] = {"Voces","Humanizar","Amplitud","Iglesia","Voz original"};
        for (int i = 0; i < 5; ++i) {
            knobs[i].setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            knobs[i].setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 20); addAndMakeVisible(knobs[i]);
            knobAtt[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(proc.params, sids[i], knobs[i]);
            knobLabels[i].setText(snames[i], juce::dontSendNotification);
            knobLabels[i].setJustificationType(juce::Justification::centred); addAndMakeVisible(knobLabels[i]);
        }
        for (auto* b : { &loadBtn, &createBtn, &playBtn }) addAndMakeVisible(*b);
        loadBtn.onClick = [this] { chooseFile(); };
        createBtn.onClick = [this] { if (proc.createChoir()) setStatus("Creando coro..."); else setStatus("Primero carga una toma."); };
        playBtn.onClick = [this] { proc.togglePlay(); };
        addAndMakeVisible(bar); addAndMakeVisible(status); addAndMakeVisible(dragBox);
        status.setJustificationType(juce::Justification::centred);
        dragBox.setJustificationType(juce::Justification::centred);
        dragBox.setColour(juce::Label::outlineColourId, juce::Colour(0xffd8a84e));
        dragBox.onDrag = [this] {
            auto f = proc.exported();
            if (f.existsAsFile()) performExternalDragDropOfFiles({ f.getFullPathName() }, false, this); };
        setStatus(proc.takeName().isEmpty() ? "Carga o suelta aqui una toma de voz sola (WAV)." : "Toma: " + proc.takeName());
        setSize(620, 430); startTimerHz(15); timerCallback();
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xff17131f));
        g.setColour(juce::Colour(0xffd8a84e)); g.setFont(juce::FontOptions(28.0f, juce::Font::bold));
        g.drawText("CORO GOSPEL", 0, 10, getWidth(), 40, juce::Justification::centred);
    }
    void resized() override
    {
        auto a = getLocalBounds().reduced(20); a.removeFromTop(45);
        loadBtn.setBounds(a.removeFromTop(34)); status.setBounds(a.removeFromTop(28));
        auto row = a.removeFromTop(52);
        for (int i = 0; i < 3; ++i) { auto c = row.removeFromLeft(580 / 3).reduced(4, 0);
            comboLabels[i].setBounds(c.removeFromTop(20)); combos[i].setBounds(c.removeFromTop(28)); }
        a.removeFromTop(6); auto kr = a.removeFromTop(105);
        for (int i = 0; i < 5; ++i) { auto c = kr.removeFromLeft(116);
            knobLabels[i].setBounds(c.removeFromTop(20)); knobs[i].setBounds(c); }
        a.removeFromTop(10); createBtn.setBounds(a.removeFromTop(40));
        a.removeFromTop(6); bar.setBounds(a.removeFromTop(16)); a.removeFromTop(8);
        auto last = a.removeFromTop(36); playBtn.setBounds(last.removeFromLeft(190));
        last.removeFromLeft(10); dragBox.setBounds(last);
    }
    bool isInterestedInFileDrag(const juce::StringArray& f) override
    { return f.size() == 1 && juce::File(f[0]).hasFileExtension("wav;aif;aiff;flac"); }
    void filesDropped(const juce::StringArray& f, int, int) override { load(juce::File(f[0])); }

private:
    void setStatus(const juce::String& s) { status.setText(s, juce::dontSendNotification); }
    void load(const juce::File& f) { juce::String e; setStatus(proc.loadTake(f, e) ? "Toma: " + f.getFileName() : e); }
    void chooseFile()
    {
        chooser = std::make_unique<juce::FileChooser>("Elige tu toma de voz", juce::File(), "*.wav;*.aif;*.aiff;*.flac");
        juce::Component::SafePointer<ChoirEditor> safe(this);
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe](const juce::FileChooser& c) { if (safe != nullptr && c.getResult().existsAsFile()) safe->load(c.getResult()); });
    }
    void timerCallback() override
    {
        const bool busy = proc.busy(), ready = !busy && proc.exported().existsAsFile();
        barValue = busy ? proc.getProgress() : (ready ? 1.0 : 0.0);
        createBtn.setEnabled(!busy); loadBtn.setEnabled(!busy); playBtn.setEnabled(ready);
        playBtn.setButtonText(proc.isPlaying() ? "Detener" : "Escuchar");
        dragBox.setText(ready ? "ARRASTRA ESTE CORO AL PLAYLIST" : "Aqui aparecera tu coro", juce::dontSendNotification);
        if (wasBusy && !busy) setStatus(proc.renderFailed() ? "No se pudo crear o guardar el coro."
                                                           : "Listo. Guardado en Documentos/Coro Gospel");
        wasBusy = busy;
    }
    ChoirProcessor& proc;
    juce::ComboBox combos[3]; juce::Label comboLabels[3], knobLabels[5], status; juce::Slider knobs[5];
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> comboAtt[3];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> knobAtt[5];
    juce::TextButton loadBtn { "Cargar toma de voz" }, createBtn { "CREAR CORO" }, playBtn { "Escuchar" };
    double barValue = 0; bool wasBusy = false;
    juce::ProgressBar bar; DragBox dragBox;
    std::unique_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* ChoirProcessor::createEditor() { return new ChoirEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ChoirProcessor(); }
