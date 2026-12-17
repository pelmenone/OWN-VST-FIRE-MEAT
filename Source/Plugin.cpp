#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "BinaryData.h"

enum { MODE, ATT, DEC, SUS, REL, CUT, DRV, PUN, PTIME, GLIDE, DET, VIB, REV, VOL,
       SH1, WP1, SH2, WP2, OSC2, SEMI, FOLD, CRUSH, RING, WOB, WRATE, GATE, ECHO, DRUNK, N };
static const char* ids[N] = {"mode","attack","decay","sustain","release","cutoff","drive","punch","punchtime","glide","detune","vibrato","reverb","gain",
 "shape1","warp1","shape2","warp2","osc2","semi2","fold","crush","ring","wobble","wobrate","gate","echo","drunk"};
static const char* names[N] = {"Mode","Attack","Decay","Sustain","Release","Cutoff","Drive","Punch","Punch Time","Glide","Detune","Vibrato","Reverb","Volume",
 "Shape 1","Warp 1","Shape 2","Warp 2","Osc 2","Semi 2","Fold","Crush","Alien Ring","Wobble","Wob Speed","Stutter","Echo","Drunk"};
static const float lo[N] = {0,.001f,.05f,0,.01f,80,0,0,.005f,0,0,0,0,0,      0,0,0,0,0,-24,0,0,0,0,.2f,0,0,0};
static const float hi[N] = {1,2,6,1,4,18000,1,36,.3f,.5f,30,1,1,1,           3,1,3,1,1,24,1,1,1,1,20,1,1,1};

struct Preset { const char* name; float v[N]; };
static const Preset presets[] = {
//                 mo att   dec  su  rel  cut   drv pun pt   gl   det vi  rev vol  s1  w1  s2  w2 o2 semi fold crsh ring wob rate gate echo drunk
 {"808 Fat",      {0,.002f,2.5f,0,  .25f,3000, .45f,18,.04f,.08f,0, 0,  0,  .8f,  0,  0,  0,  0, 0, 0,  0,  0,  0,  0,  4,  0,  0,  0}},
 {"Soft Lead",    {1,.03f, .8f, .7f,.4f, 3500, .05f,0, .02f,.05f,9, .2f,.3f,.6f,  2,  0,  0,  0, 1, 0,  0,  0,  0,  0,  4,  0,  .1f,0}},
 {"Meat Grinder", {0,.001f,2,   .4f,.2f, 7000, .8f, 28,.05f,.06f,0, 0,  0,  .55f, 0, .6f, 3, .3f,1,-12,.8f,.3f,0,  0,  4,  0,  0,  0}},
 {"Alien Frog",   {1,.001f,.4f, .3f,.2f, 2500, .3f, 24,.12f,.1f, 5, 0,  .2f,.6f,  1, .9f, 3, .7f,1, 7,  .2f,0,  .7f,.8f,11, 0,  .3f,0}},
 {"Drunk Angel",  {1,.6f,  2,   .8f,2.5f,4000, 0,   0, .02f,.25f,22,.6f,.8f,.55f, 1, .2f, 0,  0, 1, 12, .15f,0, 0,  0,  4,  0,  .5f,.8f}},
 {"Game Boy Died",{1,.001f,.6f, .5f,.3f, 12000,0,   36,.25f,0,   0, .3f,.1f,.45f, 3, .7f, 3,  0, 1, 19, 0, .85f,0,  0,  4,  .7f,.4f,.3f}},
 {"UFO Parking",  {1,.3f,  3,   .9f,1.5f,6000, 0,   12,.3f, .4f, 12,1,  .7f,.5f,  0, .5f, 0, .8f,1, 17, .4f,0,  .5f,.3f,.6f,0,  .6f,.4f}},
 {"Wub Monster",  {0,.01f, 4,   .9f,.2f, 4000, .5f, 0, .02f,.1f, 0, 0,  .1f,.6f,  2, .4f, 3,  0, 1,-12,.35f,0, 0,  1,  4.7f,0, 0,  0}},
 {"Broken Radio", {1,.01f, 1,   .6f,.3f, 1800, .9f, 0, .02f,0,   30,.2f,.2f,.5f,  3, .8f, 2, .5f,1, 1,  .5f,.6f,.3f,0,  7,  1,  .3f,.6f}},
 {"Crystal Teeth",{1,.001f,1.2f,0,  1.2f,16000,0,   5, .01f,0,   7, 0,  .6f,.55f, 0, .8f, 1, .4f,1, 19, .6f,0,  .45f,0, 4,  0,  .7f,.1f}},
};
static const int numPresets = (int) std::size (presets);

// форма волны: shape 0 синус, 1 треугольник, 2 пила, 3 квадрат; warp гнёт фазу
static float wave (double ph, float shape, float warp)
{
    const float k = .5f - .45f * warp;
    float t = (float) (ph - std::floor (ph));
    t = t < k ? .5f * t / k : .5f + .5f * (t - k) / (1 - k);
    auto one = [t] (int i) {
        if (i == 0) return std::sin (juce::MathConstants<float>::twoPi * t);
        if (i == 1) return 1 - 4 * std::abs (std::fmod (t + .25f, 1.0f) - .5f);
        if (i == 2) return 2 * std::fmod (t + .5f, 1.0f) - 1;
        return std::tanh (12 * std::sin (juce::MathConstants<float>::twoPi * t));
    };
    const int i = juce::jmin ((int) shape, 2);
    const float f = shape - (float) i;
    return one (i) * (1 - f) + one (i + 1) * f;
}

struct Voice
{
    juce::ADSR env;
    juce::dsp::StateVariableTPTFilter<float> filter;
    double p1 = 0, p2 = 0, lfo = 0, time = 0;
    float note = 60, target = 60, vel = 0;
    int key = -1;
};

class SoftBoom : public juce::AudioProcessor
{
public:
    juce::AudioProcessorValueTreeState state;
    int program = 0;
    float scope[2048] = {};
    std::atomic<int> scopePos { 0 };

    SoftBoom() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
                 state (*this, nullptr, "P", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout()
    {
        juce::AudioProcessorValueTreeState::ParameterLayout l;
        for (int i = 0; i < N; ++i)
        {
            juce::NormalisableRange<float> r (lo[i], hi[i]);
            if (i == MODE || i == OSC2 || i == SEMI) r.interval = 1;
            if (i == CUT) r.setSkewForCentre (1500);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID (ids[i], 1), names[i], r, presets[0].v[i]));
        }
        return l;
    }
    float get (int i) const { return state.getRawParameterValue (ids[i])->load(); }
    void set (int i, float v) { auto* q = state.getParameter (ids[i]); q->setValueNotifyingHost (q->convertTo0to1 (v)); }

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
        echo.setSize (1, (int) (sr * .5));
        echo.clear(); echoPos = 0;
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        buf.clear();
        for (int i = 0; i < N; ++i) p[i] = get (i);
        for (auto& v : voices) v.env.setParameters ({ p[ATT], p[DEC], p[SUS], p[REL] });

        int pos = 0;
        for (const auto m : midi)
        {
            render (buf, pos, m.samplePosition);
            pos = m.samplePosition;
            handle (m.getMessage());
        }
        render (buf, pos, buf.getNumSamples());

        juce::Reverb::Parameters rp;
        rp.roomSize = .8f; rp.damping = .4f; rp.width = 1;
        rp.wetLevel = p[REV] * .4f; rp.dryLevel = 1 - p[REV] * .3f;
        reverb.setParameters (rp);
        if (buf.getNumChannels() > 1)
            reverb.processStereo (buf.getWritePointer (0), buf.getWritePointer (1), buf.getNumSamples());

        int w = scopePos.load();
        for (int s = 0; s < buf.getNumSamples(); ++s) { scope[w] = buf.getSample (0, s); w = (w + 1) & 2047; }
        scopePos = w;
    }

    void handle (const juce::MidiMessage& m)
    {
        const bool bass = p[MODE] < .5f;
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
            v->key = key; v->target = (float) key; v->vel = m.getFloatVelocity();
            if (! legato || p[GLIDE] <= 0)
            {
                v->note = (! bass && p[GLIDE] > 0) ? lastNote : (float) key;
                v->time = 0;
                if (bass) { v->p1 = v->p2 = 0; v->env.reset(); v->filter.reset(); }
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
        const bool bass = p[MODE] < .5f, two = p[OSC2] > .5f;
        const float glide = p[GLIDE] > 0 ? 1 - std::exp (-1.0f / (p[GLIDE] * .35f * (float) rate)) : 1.0f;
        const float drive = 1 + p[DRV] * 9;
        const double tau = juce::MathConstants<double>::twoPi;
        for (int s = from; s < to; ++s)
        {
            wobPhase += tau * p[WRATE] / rate;
            gatePhase += p[WRATE] / rate; gatePhase -= std::floor (gatePhase);
            drunkPhase += tau * .7 / rate;
            const float cut = juce::jlimit (30.0f, (float) rate * .45f,
                p[CUT] * std::pow (2.0f, p[WOB] * 3 * ((float) std::sin (wobPhase) - .6f)));
            const double drunk = p[DRUNK] * .7 * (std::sin (drunkPhase) + .5 * std::sin (drunkPhase * 3.3));
            float mix = 0;
            for (auto& v : voices)
            {
                if (! v.env.isActive()) continue;
                v.note += (v.target - v.note) * glide;
                double n = v.note + drunk + p[PUN] * std::exp (-v.time / p[PTIME])
                         + p[VIB] * .3 * std::sin (v.lfo) * juce::jmin (1.0, v.time * 2);
                const double dt = 440.0 * std::pow (2.0, (n - 69) / 12) / rate;
                const double d = std::pow (2.0, p[DET] / 1200.0);
                const double dt2 = dt / d * std::pow (2.0, p[SEMI] / 12.0);
                float x = .5f * (wave (v.p1, p[SH1], p[WP1]) + wave (v.p1 + dt * .5, p[SH1], p[WP1]));
                if (two) x = .6f * (x + .5f * (wave (v.p2, p[SH2], p[WP2]) + wave (v.p2 + dt2 * .5, p[SH2], p[WP2])));
                v.p1 += dt * (two ? d : 1.0); v.p1 -= std::floor (v.p1);
                v.p2 += dt2; v.p2 -= std::floor (v.p2);
                x = std::tanh (x * drive) / std::tanh (drive);
                v.filter.setCutoffFrequency (cut);
                x = v.filter.processSample (0, x);
                mix += x * (bass ? 1.0f : .45f) * v.env.getNextSample() * (.3f + .7f * v.vel);
                v.lfo += tau * 5.2 / rate;
                v.time += 1.0 / rate;
            }
            if (p[FOLD] > 0)  mix = std::sin (mix * (1 + p[FOLD] * 7)) * (1 - p[FOLD] * .3f);
            ringPhase += tau * 317 / rate;
            mix *= 1 - p[RING] + p[RING] * (float) std::sin (ringPhase);
            if (p[CRUSH] > 0)
            {
                if (--crushCount <= 0) { crushCount = 1 + (int) (p[CRUSH] * p[CRUSH] * 30); crushHold = std::round (mix * 16) / 16; }
                mix = crushHold;
            }
            if (p[GATE] > 0 && std::fmod (gatePhase * 2, 1.0) > .5) mix *= 1 - p[GATE];
            float* e = echo.getWritePointer (0);
            const float old = e[echoPos];
            e[echoPos] = mix + old * p[ECHO] * .65f;
            echoPos = (echoPos + 1) % echo.getNumSamples();
            mix = std::tanh ((mix + old * p[ECHO]) * p[VOL]);
            for (int c = 0; c < buf.getNumChannels(); ++c) buf.setSample (c, s, mix);
        }
    }

    int getNumPrograms() override { return numPresets; }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName (int i) override { return presets[i].name; }
    void changeProgramName (int, const juce::String&) override {}
    void setCurrentProgram (int i) override { if (i != program && i >= 0 && i < numPresets) load (i); }
    void load (int i)
    {
        program = i;
        for (int k = 0; k < N; ++k) set (k, presets[i].v[k]);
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
    juce::AudioBuffer<float> echo;
    float p[N] = {}, lastNote = 60, crushHold = 0;
    double rate = 44100, wobPhase = 0, gatePhase = 0, drunkPhase = 0, ringPhase = 0;
    int next = 0, echoPos = 0, crushCount = 0;
};

static const juce::Colour ink (0xff14101c), sun (0xffffd21e), sky (0xff35c8ff);
static juce::Font toon (float h) { return juce::Font (juce::FontOptions ("Comic Sans MS", h, juce::Font::bold)); }

// круглая крутилка: дуга значения и крутящийся смайлик внутри
struct Look : juce::LookAndFeel_V4
{
    juce::Image smile = juce::ImageCache::getFromMemory (BinaryData::smile_png, BinaryData::smile_pngSize);
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override
    {
        auto c = juce::Rectangle<int> (x, y, w, h).toFloat().getCentre();
        const float r = juce::jmin (w, h) * .5f - 3, a = a0 + pos * (a1 - a0);
        g.setColour (ink); g.fillEllipse (c.x - r - 2, c.y - r - 2, 2 * r + 4, 2 * r + 4);
        juce::Path arc; arc.addCentredArc (c.x, c.y, r - 2, r - 2, 0, a0, a, true);
        g.setColour (sky); g.strokePath (arc, juce::PathStrokeType (4));
        const float s = (r - 6) * 2;
        g.drawImageTransformed (smile, juce::AffineTransform::scale (s / smile.getWidth())
            .translated (c.x - s / 2, c.y - s / 2).rotated (a, c.x, c.y));
    }
};

struct SmileButton : juce::Button
{
    juce::Image smile = juce::ImageCache::getFromMemory (BinaryData::smile_png, BinaryData::smile_pngSize);
    SmileButton() : juce::Button ({}) {}
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const int s = getHeight() - (down ? 6 : over ? 0 : 3);
        g.drawImageWithin (smile, (getHeight() - s) / 2, (getHeight() - s) / 2, s, s, juce::RectanglePlacement::centred);
        if (getWidth() > getHeight())
        {
            auto r = getLocalBounds().withTrimmedLeft (getHeight() + 4).toFloat();
            g.setColour (ink.withAlpha (.85f)); g.fillRoundedRectangle (r, 12);
            g.setColour (sun); g.setFont (toon (15)); g.drawText (getButtonText(), r, juce::Justification::centred);
        }
        else
        {
            g.setColour (ink); g.setFont (toon (26));
            g.drawText (getButtonText(), getLocalBounds(), juce::Justification::centred);
        }
    }
};

class Editor : public juce::AudioProcessorEditor, juce::Timer
{
public:
    Editor (SoftBoom& s) : AudioProcessorEditor (s), synth (s)
    {
        setLookAndFeel (&look);
        for (int i = 0; i < numPresets; ++i) box.addItem (presets[i].name, i + 1);
        box.setSelectedId (s.program + 1, juce::dontSendNotification);
        box.onChange = [this] { if (box.getSelectedId() > 0) synth.load (box.getSelectedId() - 1); };
        auto step = [this] (int d) { box.setSelectedId ((synth.program + d + numPresets) % numPresets + 1); };
        prev.setButtonText ("<"); next.setButtonText (">");
        prev.onClick = [step] { step (-1); };
        next.onClick = [step] { step (1); };
        mode.onClick = [this] { synth.set (MODE, synth.get (MODE) < .5f ? 1.0f : 0.0f); };
        osc.onClick  = [this] { synth.set (OSC2, synth.get (OSC2) < .5f ? 1.0f : 0.0f); };
        for (auto* c : std::initializer_list<juce::Component*> { &box, &prev, &next, &mode, &osc }) addAndMakeVisible (c);
        for (int j = 0; j < (int) std::size (order); ++j)
        {
            const int i = order[j];
            auto& k = knobs[i];
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            k.setPopupDisplayEnabled (true, true, this);
            addAndMakeVisible (k);
            att[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (s.state, ids[i], k);
            k.setBounds (18 + (j % 9) * 98, 320 + (j / 9) * 116, 80, 88);
        }
        prev.setBounds (300, 12, 48, 48);
        box.setBounds (356, 18, 250, 36);
        next.setBounds (614, 12, 48, 48);
        mode.setBounds (680, 14, 100, 44);
        osc.setBounds (786, 14, 104, 44);
        setSize (900, 680);
        startTimerHz (30);
    }
    ~Editor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        g.drawImage (bg, getLocalBounds().toFloat());
        g.setFont (toon (34));
        g.setColour (ink); g.drawText ("SoftBoom", 23, 17, 250, 40, juce::Justification::left);
        g.setColour (sun); g.drawText ("SoftBoom", 20, 14, 250, 40, juce::Justification::left);

        const bool two = synth.get (OSC2) > .5f;
        for (int d = 0; d < 3; ++d)
        {
            auto r = screen (d);
            g.setColour (ink.withAlpha (.8f)); g.fillRoundedRectangle (r, 16);
            g.setColour (sun); g.drawRoundedRectangle (r, 16, 3);
            g.setFont (toon (14));
            g.drawText (d == 0 ? "OSC 1" : d == 1 ? (two ? "OSC 2" : "OSC 2 (off)") : "SOUND", r.reduced (10, 6), juce::Justification::topLeft);
            auto a = r.reduced (10, 30);
            juce::Path path;
            int start = 0;
            if (d == 2)   // ловим переход через ноль, чтобы картинка не дрожала
            {
                start = (synth.scopePos.load() + 2048 - 1200) & 2047;
                for (int i = 0; i < 500; ++i, start = (start + 1) & 2047)
                    if (synth.scope[start] <= 0 && synth.scope[(start + 1) & 2047] > 0) break;
            }
            for (int i = 0; i <= 200; ++i)
            {
                const float v = d == 2 ? synth.scope[(start + i * 3) & 2047]
                              : wave (i / 100.0, synth.get (d == 0 ? SH1 : SH2), synth.get (d == 0 ? WP1 : WP2));
                const float x = a.getX() + a.getWidth() * i / 200.0f;
                const float y = a.getCentreY() - juce::jlimit (-1.0f, 1.0f, v) * a.getHeight() * .5f;
                if (i == 0) path.startNewSubPath (x, y); else path.lineTo (x, y);
            }
            g.setColour (d == 1 && ! two ? juce::Colours::grey : sky);
            g.strokePath (path, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setFont (toon (13));
        for (int i : order)
        {
            auto r = juce::Rectangle<int> (knobs[i].getX() - 8, knobs[i].getBottom() + 2, 96, 18);
            g.setColour (ink.withAlpha (.8f)); g.fillRoundedRectangle (r.toFloat().reduced (5, 0), 8);
            g.setColour (juce::Colours::white); g.drawText (names[i], r, juce::Justification::centred);
        }
    }
    // мышкой по экрану осциллятора: вправо-влево гнёт волну, вверх-вниз меняет форму
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        for (int d = 0; d < 2; ++d)
        {
            auto r = screen (d);
            if (! r.contains (e.getMouseDownPosition().toFloat())) continue;
            synth.set (d == 0 ? WP1 : WP2, juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
            synth.set (d == 0 ? SH1 : SH2, juce::jlimit (0.0f, 3.0f, 3 * (r.getBottom() - e.position.y) / r.getHeight()));
        }
    }
private:
    static juce::Rectangle<float> screen (int d) { return { 16.0f + d * 292.0f, 80.0f, 284.0f, 220.0f }; }
    void timerCallback() override
    {
        mode.setButtonText (synth.get (MODE) < .5f ? "808" : "LEAD");
        osc.setButtonText (synth.get (OSC2) < .5f ? "1 OSC" : "2 OSC");
        repaint();
    }
    SoftBoom& synth;
    Look look;
    juce::Image bg = juce::ImageCache::getFromMemory (BinaryData::bg_jpg, BinaryData::bg_jpgSize);
    juce::ComboBox box;
    SmileButton prev, next, mode, osc;
    static constexpr int order[] = { SH1, WP1, SH2, WP2, SEMI, DET, CUT, DRV, VOL,
                                     ATT, DEC, SUS, REL, PUN, PTIME, GLIDE, VIB, REV,
                                     FOLD, CRUSH, RING, WOB, WRATE, GATE, ECHO, DRUNK };
    juce::Slider knobs[N];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att[N];
};

juce::AudioProcessorEditor* SoftBoom::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SoftBoom(); }
