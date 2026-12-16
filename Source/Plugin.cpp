#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>

static const int N = 14;
static const char* ids[N]   = {"mode","attack","decay","sustain","release","cutoff","drive","punch","punchtime","glide","detune","vibrato","reverb","gain"};
static const char* names[N] = {"Mode","Attack","Decay","Sustain","Release","Cutoff","Drive","Punch","Punch Time","Glide","Detune","Vibrato","Reverb","Volume"};
static const float lo[N] = {0, .001f, .05f, 0, .01f, 80,    0,  0,  .005f, 0,   0,  0, 0, 0};
static const float hi[N] = {1, 2,     6,    1, 4,    18000, 1,  36, .3f,   .5f, 30, 1, 1, 1};

struct Preset { const char* name; float v[N]; };
static const Preset presets[] = {
 //              mode att    dec  sus  rel  cut   drv  pun ptime glide det vib  rev  vol
 {"808 Fat",     {0, .002f, 2.5f, 0,  .25f, 3000, .45f, 18, .04f, .08f, 0,  0,   0,   .8f}},
 {"808 Dirty",   {0, .001f, 2.0f, .2f,.2f,  6000, .9f,  24, .03f, .06f, 0,  0,   0,   .65f}},
 {"808 Long Sub",{0, .005f, 5.0f, .3f,.6f,  800,  .15f, 12, .06f, .15f, 0,  0,   0,   .85f}},
 {"808 Punch",   {0, .001f, .7f,  0,  .1f,  5000, .55f, 34, .025f,0,    0,  0,   0,   .75f}},
 {"Soft Lead",   {1, .03f,  .8f,  .7f,.4f,  3500, .05f, 0,  .02f, .05f, 9,  .2f, .3f, .6f}},
 {"Dream Lead",  {1, .15f,  1.5f, .8f,1.4f, 2500, 0,    0,  .02f, 0,    16, .25f,.65f,.55f}},
 {"Flute Lead",  {1, .08f,  .5f,  .9f,.3f,  1200, 0,    0,  .02f, .08f, 3,  .45f,.35f,.7f}},
};
static const int numPresets = (int) std::size (presets);

struct Voice
{
    juce::ADSR env;
    juce::dsp::StateVariableTPTFilter<float> filter;
    double p1 = 0, p2 = 0, p3 = 0, lfo = 0, time = 0;
    float note = 60, target = 60, vel = 0;
    int key = -1;

    // пила со сглаживанием (polyBLEP), чтобы не было «песка»
    static float saw (double& p, double dt)
    {
        double v = 2 * p - 1;
        if (p < dt)          { double t = p / dt;       v -= t + t - t * t - 1; }
        else if (p > 1 - dt) { double t = (p - 1) / dt; v -= t * t + t + t + 1; }
        p += dt; if (p >= 1) p -= 1;
        return (float) v;
    }
};

class SoftBoom : public juce::AudioProcessor
{
public:
    juce::AudioProcessorValueTreeState state;
    int program = 0;

    SoftBoom() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
                 state (*this, nullptr, "P", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        for (int i = 0; i < N; ++i)
        {
            juce::NormalisableRange<float> r (lo[i], hi[i]);
            if (i == 0) r.interval = 1;
            if (i == 5) r.setSkewForCentre (1500);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID (ids[i], 1), names[i], r, presets[0].v[i]));
        }
        return l;
    }

    void prepareToPlay (double sr, int block) override
    {
        rate = sr;
        for (auto& v : voices)
        {
            v.env.setSampleRate (sr);
            v.filter.prepare ({ sr, (juce::uint32) block, 1 });
            v.env.reset(); v.filter.reset(); v.key = -1;
        }
        held.clear();
        reverb.setSampleRate (sr);
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        buf.clear();
        for (int i = 0; i < N; ++i) p[i] = state.getRawParameterValue (ids[i])->load();
        for (auto& v : voices)
        {
            v.env.setParameters ({ p[1], p[2], p[3], p[4] });
            v.filter.setCutoffFrequency (juce::jmin (p[5], (float) rate * .45f));
        }

        int pos = 0;
        for (const auto m : midi)
        {
            render (buf, pos, m.samplePosition);
            pos = m.samplePosition;
            handle (m.getMessage());
        }
        render (buf, pos, buf.getNumSamples());

        juce::Reverb::Parameters rp;
        rp.roomSize = .75f; rp.damping = .5f; rp.width = 1;
        rp.wetLevel = p[12] * .4f; rp.dryLevel = 1 - p[12] * .3f;
        reverb.setParameters (rp);
        if (buf.getNumChannels() > 1)
            reverb.processStereo (buf.getWritePointer (0), buf.getWritePointer (1), buf.getNumSamples());
    }

    void handle (const juce::MidiMessage& m)
    {
        const bool bass = p[0] < .5f;
        const int key = m.getNoteNumber();
        if (m.isNoteOn())
        {
            Voice* v = &voices[0];
            const bool legato = bass && ! held.isEmpty();
            if (! bass)
            {
                for (auto& c : voices) if (! c.env.isActive()) { v = &c; break; }
                if (v->env.isActive()) v = &voices[next++ % 8];
            }
            held.addIfNotAlreadyThere (key);
            v->key = key;
            v->target = (float) key;
            v->vel = m.getFloatVelocity();
            if (! legato || p[9] <= 0)
            {
                v->note = (! bass && p[9] > 0) ? lastNote : (float) key;
                v->time = 0;
                if (bass) { v->p1 = 0; v->env.reset(); v->filter.reset(); }
                v->env.noteOn();
            }
            lastNote = (float) key;
        }
        else if (m.isNoteOff())
        {
            held.removeFirstMatchingValue (key);
            for (auto& v : voices)
                if (v.key == key)
                {
                    if (bass && ! held.isEmpty()) { v.key = held.getLast(); v.target = (float) v.key; }
                    else v.env.noteOff();
                }
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            held.clear();
            for (auto& v : voices) v.env.noteOff();
        }
    }

    void render (juce::AudioBuffer<float>& buf, int from, int to)
    {
        const bool bass = p[0] < .5f;
        const float glide = p[9] > 0 ? 1 - std::exp (-1.0f / (p[9] * .35f * (float) rate)) : 1.0f;
        const float drive = 1 + p[6] * 9;
        for (int s = from; s < to; ++s)
        {
            float mix = 0;
            for (auto& v : voices)
            {
                if (! v.env.isActive()) continue;
                v.note += (v.target - v.note) * glide;
                double n = v.note;
                if (bass) n += p[7] * std::exp (-v.time / p[8]);                 // «удар» 808
                else      n += p[11] * .25 * std::sin (v.lfo) * juce::jmin (1.0, v.time * 2); // вибрато
                const double dt = 440.0 * std::pow (2.0, (n - 69) / 12) / rate;
                const double tau = juce::MathConstants<double>::twoPi;
                float x;
                if (bass)
                {
                    x = (float) std::sin (tau * v.p1);
                    v.p1 += dt; v.p1 -= std::floor (v.p1);
                    x = std::tanh (x * drive) / std::tanh (drive);
                    x = v.filter.processSample (0, x);
                }
                else
                {
                    const double d = std::pow (2.0, p[10] / 1200.0);
                    x = .3f * (Voice::saw (v.p1, dt * d) + Voice::saw (v.p2, dt / d))
                        + .45f * (float) std::sin (tau * v.p3);
                    v.p3 += dt; v.p3 -= std::floor (v.p3);
                    x = v.filter.processSample (0, x);
                    x = std::tanh (x * (1 + p[6] * 3)) * .45f;
                }
                mix += x * v.env.getNextSample() * (.3f + .7f * v.vel);
                v.lfo += tau * 5.2 / rate;
                v.time += 1.0 / rate;
            }
            mix = std::tanh (mix * p[13]);   // мягкий лимитер
            for (int c = 0; c < buf.getNumChannels(); ++c) buf.setSample (c, s, mix);
        }
    }

    int getNumPrograms() override { return numPresets; }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName (int i) override { return presets[i].name; }
    void changeProgramName (int, const juce::String&) override {}
    void setCurrentProgram (int i) override
    {
        if (i == program || i < 0 || i >= numPresets) return;
        load (i);
    }
    void load (int i)
    {
        program = i;
        for (int k = 0; k < N; ++k)
        {
            auto* par = state.getParameter (ids[k]);
            par->setValueNotifyingHost (par->convertTo0to1 (presets[i].v[k]));
        }
    }

    void getStateInformation (juce::MemoryBlock& d) override
    {
        auto t = state.copyState();
        t.setProperty ("program", program, nullptr);
        if (auto xml = t.createXml()) copyXmlToBinary (*xml, d);
    }
    void setStateInformation (const void* d, int size) override
    {
        if (auto xml = getXmlFromBinary (d, size))
        {
            auto t = juce::ValueTree::fromXml (*xml);
            program = juce::jlimit (0, numPresets - 1, (int) t.getProperty ("program", 0));
            state.replaceState (t);
        }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "SoftBoom"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5; }

private:
    Voice voices[8];
    juce::Array<int> held;
    juce::Reverb reverb;
    float p[N] = {}, lastNote = 60;
    double rate = 44100;
    int next = 0;
};

class Editor : public juce::AudioProcessorEditor
{
public:
    Editor (SoftBoom& s) : AudioProcessorEditor (s), synth (s)
    {
        for (int i = 0; i < numPresets; ++i) box.addItem (presets[i].name, i + 1);
        box.setSelectedId (s.program + 1, juce::dontSendNotification);
        box.onChange = [this] { synth.load (box.getSelectedId() - 1); };
        addAndMakeVisible (box);
        for (int i = 1; i < N; ++i)
        {
            auto& k = knobs[i];
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            k.setPopupDisplayEnabled (true, false, this);
            k.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xffff5fa2));
            addAndMakeVisible (k);
            att[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s.state, ids[i], k);
        }
        setSize (700, 320);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff17131f));
        g.setColour (juce::Colours::white);
        g.setFont (28.0f);
        g.drawText ("SoftBoom", 20, 15, 200, 35, juce::Justification::left);
        g.setFont (14.0f);
        for (int i = 1; i < N; ++i)
            g.drawText (names[i], knobs[i].getX() - 10, knobs[i].getBottom(), knobs[i].getWidth() + 20, 20, juce::Justification::centred);
    }
    void resized() override
    {
        box.setBounds (440, 18, 240, 30);
        for (int i = 1; i < N; ++i)
            knobs[i].setBounds (20 + ((i - 1) % 7) * 96, 80 + ((i - 1) / 7) * 115, 80, 80);
    }
private:
    SoftBoom& synth;
    juce::ComboBox box;
    juce::Slider knobs[N];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att[N];
};

juce::AudioProcessorEditor* SoftBoom::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SoftBoom(); }
