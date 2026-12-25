#include "ChordEngine.h"
#include <cmath>

struct Sound : juce::SynthesiserSound {
    bool appliesToNote(int) override { return true; }
    bool appliesToChannel(int) override { return true; }
};

struct Voice : juce::SynthesiserVoice {
    juce::ADSR env; double phase = 0, delta = 0; float level = 0;
    bool canPlaySound(juce::SynthesiserSound*) override { return true; }
    void startNote(int n, float v, juce::SynthesiserSound*, int) override {
        phase = 0; level = v * 0.11f;
        delta = juce::MathConstants<double>::twoPi * juce::MidiMessage::getMidiNoteInHertz(n) / getSampleRate();
        env.setSampleRate(getSampleRate()); env.setParameters({0.005f, 0.4f, 0.4f, 0.15f}); env.noteOn();
    }
    void stopNote(float, bool tail) override { if (tail) env.noteOff(); else { env.reset(); clearCurrentNote(); } }
    void pitchWheelMoved(int) override {}
    void controllerMoved(int, int) override {}
    using juce::SynthesiserVoice::renderNextBlock;
    void renderNextBlock(juce::AudioBuffer<float>& out, int start, int num) override {
        for (int i = start; i < start + num && env.isActive(); ++i) {
            const float x = level * env.getNextSample() * (float) (std::sin(phase) + 0.3 * std::sin(2 * phase));
            phase += delta;
            for (int c = 0; c < out.getNumChannels(); ++c) out.addSample(c, i, x);
        }
        if (!env.isActive()) clearCurrentNote();
    }
};

class Processor : public juce::AudioProcessor {
public:
    Settings settings; Song song;
    std::atomic<double> bpm {94.0}, position {0.0};
    std::atomic<bool> playing {false}, changed {false};

    Processor() : AudioProcessor(BusesProperties().withOutput("Out", juce::AudioChannelSet::stereo(), true)) {
        for (int i = 0; i < 24; ++i) synth.addVoice(new Voice());
        synth.addSound(new Sound());
        regenerate();
    }
    void regenerate() {
        auto next = makeSong(settings);
        const juce::SpinLock::ScopedLockType l(lock);
        song = std::move(next); changed = true;
    }
    juce::File writeMidi() const {
        juce::MidiMessageSequence seq;
        seq.addEvent(juce::MidiMessage::tempoMetaEvent((int) (60000000.0 / bpm.load())));
        for (auto& n : song.notes) {
            seq.addEvent(juce::MidiMessage::noteOn(1, n.pitch, n.velocity), n.start * 960);
            seq.addEvent(juce::MidiMessage::noteOff(1, n.pitch), (n.start + n.length) * 960);
        }
        seq.addEvent(juce::MidiMessage::endOfTrack(), song.beats * 960);
        seq.sort(); seq.updateMatchedPairs();
        juce::MidiFile midi; midi.setTicksPerQuarterNote(960); midi.addTrack(seq);
        auto file = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getNonexistentChildFile("UrbanChords_" + juce::String(settings.seed), ".mid");
        juce::FileOutputStream out(file);
        if (!out.openedOk() || !midi.writeTo(out)) return {};
        return file;
    }
    void prepareToPlay(double sr, int) override { synth.setCurrentPlaybackSampleRate(sr); expected = -1; }
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override {
        audio.clear(); midi.clear();
        const int num = audio.getNumSamples();
        double tempo = bpm, pos = clock; bool host = false;
        if (auto* head = getPlayHead())
            if (auto p = head->getPosition()) {
                if (p->getBpm()) tempo = *p->getBpm();
                if (p->getIsPlaying() && p->getPpqPosition()) { pos = *p->getPpqPosition(); host = true; }
                if (p->getBpm()) bpm = tempo;
            }
        const juce::SpinLock::ScopedTryLockType l(lock);
        const bool run = playing && l.isLocked();
        const double block = num * tempo / (60.0 * getSampleRate());
        if (!run || changed.exchange(false) || std::abs(pos - expected) > 0.01)
            for (int n = 0; n < 128; ++n) midi.addEvent(juce::MidiMessage::noteOff(1, n), 0);
        if (run) {
            auto add = [&](double t, const juce::MidiMessage& m) {
                double d = std::fmod(t - pos, song.beats);
                if (d < 0) d += song.beats;
                if (d < block) midi.addEvent(m, juce::jlimit(0, num - 1, (int) (d / block * num)));
            };
            for (auto& n : song.notes) {
                add(n.start + n.length, juce::MidiMessage::noteOff(1, n.pitch));
                add(n.start, juce::MidiMessage::noteOn(1, n.pitch, n.velocity));
            }
            position = std::fmod(std::fmod(pos, song.beats) + song.beats, song.beats);
            expected = pos + block;
            clock = host ? 0.0 : pos + block;
        } else { clock = 0; expected = -1; position = 0; }
        synth.renderNextBlock(audio, midi, 0, num);
    }
    void getStateInformation(juce::MemoryBlock& data) override {
        juce::MemoryOutputStream o(data, false);
        for (int v : {settings.genre, settings.key, settings.mode, settings.bars, settings.color, settings.inversion, settings.seed}) o.writeInt(v);
        o.writeDouble(bpm);
    }
    void setStateInformation(const void* data, int size) override {
        if (size < 36) return;
        juce::MemoryInputStream in(data, (size_t) size, false);
        auto read = [&](int lo, int hi) { return juce::jlimit(lo, hi, in.readInt()); };
        settings.genre = read(0, 7); settings.key = read(0, 11); settings.mode = read(0, 1);
        settings.bars = read(2, 16); settings.color = read(0, 5); settings.inversion = read(0, 3);
        settings.seed = in.readInt(); bpm = in.readDouble();
        regenerate();
    }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Urban Chords Pro"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0.2; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
private:
    juce::Synthesiser synth; juce::SpinLock lock;
    double clock = 0, expected = -1;
};

static const juce::Colour night(0xff1d1630), panel(0xff2c2346), mango(0xffffb238), coral(0xffff6b6b), paper(0xfff2eefc);

struct DragPad : juce::Component {
    Processor& p; bool dragging = false;
    DragPad(Processor& pr) : p(pr) { setMouseCursor(juce::MouseCursor::DraggingHandCursor); }
    void paint(juce::Graphics& g) override {
        g.setColour(mango); g.fillRoundedRectangle(getLocalBounds().toFloat(), 8.0f);
        g.setColour(night); g.setFont(17.0f);
        g.drawText(juce::String::fromUTF8("Arrastra el MIDI a tu pista"), getLocalBounds(), juce::Justification::centred);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (dragging || e.getDistanceFromDragStart() < 5) return;
        auto file = p.writeMidi();
        if (file.existsAsFile())
            dragging = juce::DragAndDropContainer::performExternalDragDropOfFiles({file.getFullPathName()}, false, this);
    }
    void mouseUp(const juce::MouseEvent&) override { dragging = false; }
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer {
    Processor& p;
    juce::ComboBox genre, key, mode, bars, color, inversion;
    juce::Slider bpm {juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft};
    juce::TextButton play {"Play"}, random {"Nueva idea"};
    DragPad drag;
public:
    Editor(Processor& pr) : AudioProcessorEditor(pr), p(pr), drag(pr) {
        for (int i = 0; i < 8; ++i) genre.addItem(juce::String::fromUTF8(genres[i].name), i + 1);
        key.addItemList({"Do","Do#","Re","Mib","Mi","Fa","Fa#","Sol","Lab","La","Sib","Si"}, 1);
        mode.addItemList({"Menor","Mayor"}, 1);
        for (int b : {2, 4, 8, 16}) bars.addItem(juce::String(b) + " compases", b);
        color.addItemList({juce::String::fromUTF8("Según género"), juce::String::fromUTF8("Tríadas"), juce::String::fromUTF8("Séptimas"), "Novenas", "Sus2", "Sus4"}, 1);
        inversion.addItemList({"Fundamental", juce::String::fromUTF8("1.ª inversión"), juce::String::fromUTF8("2.ª inversión"), juce::String::fromUTF8("3.ª inversión")}, 1);
        for (auto* c : {&genre, &key, &mode, &bars, &color, &inversion}) { addAndMakeVisible(c); c->onChange = [this] { apply(); }; }
        bpm.setRange(60, 220, 1); bpm.onValueChange = [this] { p.bpm = bpm.getValue(); };
        play.onClick = [this] { p.playing = !p.playing.load(); };
        random.onClick = [this] { p.settings.seed = juce::Random::getSystemRandom().nextInt(1000000); p.regenerate(); };
        for (juce::Component* c : {(juce::Component*) &bpm, (juce::Component*) &play, (juce::Component*) &random, (juce::Component*) &drag}) addAndMakeVisible(c);
        refresh(); setSize(840, 520); startTimerHz(30);
    }
    void apply() {
        auto& s = p.settings;
        const int g = genre.getSelectedId() - 1;
        if (g != s.genre) p.bpm = genres[g].bpm;
        s.genre = g; s.key = key.getSelectedId() - 1; s.mode = mode.getSelectedId() - 1;
        s.bars = bars.getSelectedId(); s.color = color.getSelectedId() - 1; s.inversion = inversion.getSelectedId() - 1;
        p.regenerate();
    }
    void refresh() {
        const auto& s = p.settings; const auto no = juce::dontSendNotification;
        genre.setSelectedId(s.genre + 1, no); key.setSelectedId(s.key + 1, no); mode.setSelectedId(s.mode + 1, no);
        bars.setSelectedId(s.bars, no); color.setSelectedId(s.color + 1, no); inversion.setSelectedId(s.inversion + 1, no);
        bpm.setValue(p.bpm, no); play.setButtonText(p.playing ? "Stop" : "Play");
    }
    void timerCallback() override { refresh(); repaint(); }
    void resized() override {
        juce::Component* top[] = {&genre, &key, &mode, &bars, &color, &inversion};
        for (int i = 0; i < 6; ++i) top[i]->setBounds(16 + i * 136, 52, 128, 30);
        bpm.setBounds(16, 92, 140, 30); play.setBounds(168, 92, 100, 30); random.setBounds(276, 92, 140, 30);
        drag.setBounds(16, 456, 808, 48);
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(night);
        g.setColour(paper); g.setFont(26.0f);
        g.drawText("Urban Chords Pro", 16, 10, 400, 32, juce::Justification::centredLeft);
        const juce::Rectangle<float> roll(16, 170, 808, 274);
        g.setColour(panel); g.fillRect(roll);
        const auto& song = p.song;
        const float perBeat = roll.getWidth() / (float) song.beats;
        g.setFont(song.chords.size() > 8 ? 11.0f : 18.0f);
        for (int i = 0; i < song.chords.size(); ++i) {
            const float x = roll.getX() + i * 4 * perBeat;
            g.setColour(paper); g.drawText(song.chords[i], juce::Rectangle<float>(x, 136, 4 * perBeat, 28), juce::Justification::centred);
            g.setColour(paper.withAlpha(0.2f)); g.drawVerticalLine((int) x, roll.getY(), roll.getBottom());
        }
        const float row = roll.getHeight() / 60.0f; // notas MIDI 36 a 95
        for (auto& n : song.notes) {
            g.setColour(n.bass ? coral : mango);
            g.fillRect(roll.getX() + (float) n.start * perBeat, roll.getBottom() - (n.pitch - 35) * row,
                       juce::jmax(2.0f, (float) n.length * perBeat - 1), row - 0.5f);
        }
        if (p.playing) { g.setColour(paper); g.drawVerticalLine((int) (roll.getX() + p.position * perBeat), roll.getY(), roll.getBottom()); }
    }
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
