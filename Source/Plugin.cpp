#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "BinaryData.h"

enum { MODE, ATT, DEC, SUS, REL, CUT, DRV, PUN, PTIME, GLIDE, DET, VIB, REV, VOL,
       SH1, WP1, SH2, WP2, OSC2, SEMI, FOLD, CRUSH, RING, WOB, WRATE, GATE, ECHO, DRUNK, CLIP, DTIME, EMODE, EFB, RFREQ, GDIV, RSIZE, DSPEED, N };
static const char* ids[N] = {"mode","attack","decay","sustain","release","cutoff","drive","punch","punchtime","glide","detune","vibrato","reverb","gain",
 "shape1","warp1","shape2","warp2","osc2","semi2","fold","crush","ring","wobble","wobrate","gate","echo","drunk","clip","etime","emode","efb","rfreq","gdiv","rsize","dspeed"};
static const char* names[N] = {"Mode","Attack","Decay","Sustain","Release","Cutoff","Drive","Punch","Punch Time","Glide","Detune","Vibrato","Reverb","Volume",
 "Shape 1","Warp 1","Shape 2","Warp 2","Osc 2","Semi 2","Fold","Crush","Alien Ring","Wobble","Wob Speed","Stutter","Echo","Drunk","Clip","Time","Mode","Feedback","Freq","Rate","Size","Speed"};
static const float lo[N] = {0,.001f,.05f,0,.01f,80,0,0,.005f,0,0,0,0,0,      0,0,0,0,0,-24,0,0,0,0,.2f,0,0,0, 0,0,0,0,30,0,0,.1f};
static const float hi[N] = {1,2,6,1,4,18000,1,36,.3f,.5f,30,1,1,1,           3,1,3,1,1,24,1,1,1,1,20,1,1,1,1, 4,2,.9f,2000,2,1,6};

struct Preset { const char* name; float v[N]; };
static const Preset presets[] = {
//  mode att  dec sus rel cut drv pun pt gl det vib rev vol s1 w1 s2 w2 o2 semi fold crush ring wob rate gate echo drunk clip
 {"JERK 808 Clip",   {0,.001f,1.2f,.3f,.12f,5000,.6f,24,.03f,.04f,0,0,0,.7f, 0,0,0,0,0,0, 0,0,0,0,4,0,0,0,.5f}},
 {"BLOWN 808",       {0,.001f,2.5f,.4f,.2f,9000,1,28,.04f,.07f,0,0,0,.55f, 1,.3f,3,0,1,-12, .25f,.15f,0,0,4,0,0,0,.85f}},
 {"FLEXTRICK Glide", {0,.002f,3,.5f,.3f,2500,.5f,12,.05f,.3f,0,0,0,.75f, 0,.15f,0,0,0,0, 0,0,0,0,4,0,0,0,.25f}},
 {"JERK Pluck",      {1,.001f,.18f,0,.12f,6000,.3f,7,.012f,0,6,0,.15f,.65f, 3,.55f,2,0,1,12, 0,.2f,0,0,4,0,.25f,0,.15f}},
 {"JERK Siren",      {1,.01f,.5f,.8f,.15f,7000,.4f,12,.25f,.25f,14,.8f,.15f,.45f, 2,.4f,3,.2f,1,7, 0,0,0,0,4,0,.3f,0,.3f}},
 {"FLEX Bells",      {1,.001f,1.4f,0,1.4f,11000,0,0,.02f,0,5,.1f,.45f,.65f, 0,.55f,0,.2f,1,19, .2f,0,0,0,4,0,.45f,.08f,0}},
 {"SLEEPCORE Lull",  {1,.4f,2,.8f,2.5f,1600,0,0,.02f,.1f,14,.2f,.85f,.6f, 1,0,0,0,1,12, 0,.18f,0,0,4,0,.45f,.35f,0}},
 {"SLEEPCORE Fog",   {1,1.2f,4,.9f,3.5f,900,.1f,0,.02f,0,24,.15f,1,.65f, 2,.2f,1,.3f,1,-12, 0,.3f,0,.1f,.4f,0,.5f,.55f,0}},
 {"RAGE Lead",       {1,.005f,.6f,.8f,.2f,9000,.9f,0,.02f,.05f,22,.1f,.2f,.4f, 2,0,3,.25f,1,12, .15f,0,0,0,4,0,.2f,0,.7f}},
 {"DEMON Choir",     {1,.2f,2,.8f,1.2f,2200,.6f,0,.02f,.2f,28,.4f,.6f,.5f, 2,.8f,3,.7f,1,-12, .45f,.25f,.2f,0,4,0,.3f,.4f,.35f}},
};
static const int numPresets = (int) std::size (presets);
static float presetValue (int i, int k)
{
    static const float extra[] = { 3, 0, .45f, 317, 1, .8f, .7f };
    return k <= CLIP ? presets[i].v[k] : extra[k - DTIME];
}
// понятные числа: проценты, мс, герцы
static juce::String show (int i, float v)
{
    if (i == ATT || i == DEC || i == REL || i == PTIME || i == GLIDE)
        return v < 1 ? juce::String (juce::roundToInt (v * 1000)) + " ms" : juce::String (v, 2) + " s";
    if (i == CUT || i == RFREQ) return juce::String (juce::roundToInt (v)) + " Hz";
    if (i == WRATE || i == DSPEED) return juce::String (v, 1) + " Hz";
    if (i == SEMI || i == PUN) return juce::String (juce::roundToInt (v)) + " st";
    if (i == DET) return juce::String (juce::roundToInt (v)) + " ct";
    if (i == SH1 || i == SH2) return juce::String (v, 1);
    return juce::String (juce::roundToInt (v * 100)) + "%";
}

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
            if (i == MODE || i == OSC2 || i == SEMI || i == DTIME || i == EMODE || i == GDIV) r.interval = 1;
            if (i == CUT) r.setSkewForCentre (1500);
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID (ids[i], 1), names[i], r, presetValue (0, i),
                   juce::AudioParameterFloatAttributes().withStringFromValueFunction ([i] (float v, int) { return show (i, v); })));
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
        echo.setSize (2, (int) (sr * 4));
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

        if (auto* head = getPlayHead())
            if (auto info = head->getPosition())
                if (auto t = info->getBpm()) bpm = juce::jmax (40.0, *t);

        if (buf.getNumChannels() > 1)
        {
            static const double beats[] = { 2, 1, .75, .5, .25 };
            const int len = echo.getNumSamples(), m = (int) p[EMODE];
            const int delay = juce::jlimit (1, len - 1, (int) (beats[(int) p[DTIME]] * 60 / bpm * rate));
            auto* L = buf.getWritePointer (0); auto* R = buf.getWritePointer (1);
            auto* eL = echo.getWritePointer (0); auto* eR = echo.getWritePointer (1);
            for (int i = 0; i < buf.getNumSamples(); ++i)
            {
                const int rd = (echoPos - delay + len) % len;
                const float a = eL[rd], b = eR[rd], in = L[i], fb = m == 2 ? 0.0f : p[EFB];
                eL[echoPos] = in + (m == 1 ? b : a) * fb;                 // 1 = пинг-понг
                eR[echoPos] = (m == 1 ? 0.0f : in) + (m == 1 ? a : b) * fb;
                L[i] += a * p[ECHO]; R[i] += b * p[ECHO];
                echoPos = (echoPos + 1) % len;
            }
            juce::Reverb::Parameters rp;
            rp.roomSize = p[RSIZE]; rp.damping = .4f; rp.width = 1;
            rp.wetLevel = p[REV] * .4f; rp.dryLevel = 1 - p[REV] * .3f;
            reverb.setParameters (rp);
            if (p[REV] > 0) reverb.processStereo (L, R, buf.getNumSamples());
        }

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
        const double d = std::exp2 (p[DET] / 1200.0), semi = std::exp2 (p[SEMI] / 12.0);
        for (int s = from; s < to; ++s)
        {
            wobPhase += tau * p[WRATE] / rate;
            gatePhase += bpm / 60 * (1 << (int) p[GDIV]) / rate; gatePhase -= std::floor (gatePhase);
            drunkPhase += tau * p[DSPEED] / rate;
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
                const double dt = 440.0 * std::exp2 ((n - 69) / 12) / rate;
                const double dt2 = dt / d * semi;
                float x = .5f * (wave (v.p1, p[SH1], p[WP1]) + wave (v.p1 + dt * .5, p[SH1], p[WP1]));
                if (two) x = .6f * (x + .5f * (wave (v.p2, p[SH2], p[WP2]) + wave (v.p2 + dt2 * .5, p[SH2], p[WP2])));
                v.p1 += dt * (two ? d : 1.0); v.p1 -= std::floor (v.p1);
                v.p2 += dt2; v.p2 -= std::floor (v.p2);
                x = std::tanh (x * drive) / std::tanh (drive);
                if (s == from || (s & 15) == 0) v.filter.setCutoffFrequency (cut);
                x = v.filter.processSample (0, x);
                mix += x * (bass ? 1.0f : .45f) * v.env.getNextSample() * (.3f + .7f * v.vel);
                v.lfo += tau * 5.2 / rate;
                v.time += 1.0 / rate;
            }
            if (p[FOLD] > 0)  mix = std::sin (mix * (1 + p[FOLD] * 7)) * (1 - p[FOLD] * .3f);
            ringPhase += tau * p[RFREQ] / rate;
            mix *= 1 - p[RING] + p[RING] * (float) std::sin (ringPhase);
            if (p[CRUSH] > 0)
            {
                if (--crushCount <= 0) { crushCount = 1 + (int) (p[CRUSH] * p[CRUSH] * 30); crushHold = std::round (mix * 16) / 16; }
                mix = crushHold;
            }
            if (p[GATE] > 0 && gatePhase > .5) mix *= 1 - p[GATE];
            mix = std::tanh (mix);
            mix = juce::jlimit (-1.0f, 1.0f, mix * (1 + p[CLIP] * 12)) * (1 - p[CLIP] * .25f) * p[VOL];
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
        for (int k = 0; k < N; ++k) set (k, presetValue (i, k));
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
    const juce::String getName() const override { return "pelmenone vst"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5; }

private:
    Voice voices[8];
    juce::Array<int> held;
    juce::Reverb reverb;
    juce::AudioBuffer<float> echo;
    float p[N] = {}, lastNote = 60, crushHold = 0;
    double bpm = 140, rate = 44100, wobPhase = 0, gatePhase = 0, drunkPhase = 0, ringPhase = 0;
    int next = 0, echoPos = 0, crushCount = 0;
};

static const juce::Colour blood (0xffc4000f), bone (0xffe4e0dc), coal (0xee0b0708);
struct Fonts
{
    juce::Typeface::Ptr main = juce::Typeface::createSystemTypefaceFor (BinaryData::main_ttf, (size_t) BinaryData::main_ttfSize);
    juce::Typeface::Ptr title = juce::Typeface::createSystemTypefaceFor (BinaryData::title_ttf, (size_t) BinaryData::title_ttfSize);
};
static juce::Font txt (float h)   { juce::SharedResourcePointer<Fonts> f; return juce::Font (juce::FontOptions (f->main).withHeight (h)); }
static juce::Font title (float h) { juce::SharedResourcePointer<Fonts> f; return juce::Font (juce::FontOptions (f->title).withHeight (h)); }

struct Look : juce::LookAndFeel_V4
{
    juce::Image verity = juce::ImageCache::getFromMemory (BinaryData::smile_png, BinaryData::smile_pngSize).rescaled (128, 128, juce::Graphics::highResamplingQuality);
    Look()
    {
        setColour (juce::ComboBox::backgroundColourId, coal);
        setColour (juce::ComboBox::textColourId, bone);
        setColour (juce::ComboBox::outlineColourId, blood);
        setColour (juce::ComboBox::arrowColourId, blood);
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff0b0708));
        setColour (juce::PopupMenu::highlightedBackgroundColourId, blood);
        setColour (juce::TextButton::buttonColourId, coal);
        setColour (juce::TextButton::textColourOffId, bone);
    }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return txt (20); }
    juce::Font getPopupMenuFont() override { return txt (18); }
    juce::Font getTextButtonFont (juce::TextButton&, int) override { return txt (20); }
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override
    {
        auto c = juce::Rectangle<int> (x, y, w, h).toFloat().getCentre();
        const float r = juce::jmin (w, h) * .5f - 2, a = a0 + pos * (a1 - a0), s = (r - 6) * 2;
        juce::Path back, arc;
        back.addCentredArc (c.x, c.y, r - 2, r - 2, 0, a0, a1, true);
        arc.addCentredArc (c.x, c.y, r - 2, r - 2, 0, a0, a, true);
        g.setColour (juce::Colour (0xff2b2426)); g.strokePath (back, juce::PathStrokeType (4));
        g.setColour (blood); g.strokePath (arc, juce::PathStrokeType (4));
        const auto turn = juce::AffineTransform::rotation (a, c.x, c.y);
        g.drawImageTransformed (verity, juce::AffineTransform::scale (s / verity.getWidth())
            .translated (c.x - s / 2, c.y - s / 2).followedBy (turn));
        juce::Path arrow;   // стрелка между глаз
        arrow.addArrow ({ c.x, c.y + s * .05f, c.x, c.y - s * .49f }, s * .09f, s * .24f, s * .22f);
        g.setColour (blood); g.fillPath (arrow, turn);
    }
};

class Editor : public juce::AudioProcessorEditor, juce::Timer
{
public:
    Editor (SoftBoom& s) : AudioProcessorEditor (s), synth (s)
    {
        setOpaque (true);
        setLookAndFeel (&look);
        for (int i = 0; i < numPresets; ++i) box.addItem (presets[i].name, i + 1);
        box.setSelectedId (s.program + 1, juce::dontSendNotification);
        box.onChange = [this] { if (box.getSelectedId() > 0) synth.load (box.getSelectedId() - 1); };
        auto step = [this] (int d) { box.setSelectedId ((synth.program + d + numPresets) % numPresets + 1); };
        prev.onClick = [step] { step (-1); };
        next.onClick = [step] { step (1); };
        mode.onClick = [this] { synth.set (MODE, synth.get (MODE) < .5f ? 1.0f : 0.0f); };
        osc.onClick  = [this] { synth.set (OSC2, synth.get (OSC2) < .5f ? 1.0f : 0.0f); };
        for (auto* c : std::initializer_list<juce::Component*> { &box, &prev, &next, &mode, &osc, &tabSynth, &tabFx, &eTime, &eMode, &gDiv }) addAndMakeVisible (c);

        put (SH1, 70, 228);  put (WP1, 172, 228);
        put (SH2, 322, 228); put (WP2, 416, 228); put (SEMI, 510, 228); put (DET, 604, 228);
        put (CUT, 744, 110); put (DRV, 876, 110); put (VOL, 810, 210);
        for (int i = 0; i < 4; ++i)
        {
            put (ATT + i, 36 + i * 92, 438);
            put (PUN + i, 418 + (i % 2) * 150 + 30, 362 + (i / 2) * 84);
        }
        // FX: 8 карточек, у каждой свой график и ручки
        const int fx[8][3] = { {CLIP,-1,-1}, {FOLD,-1,-1}, {CRUSH,-1,-1}, {RING,RFREQ,-1},
                               {WOB,WRATE,-1}, {GATE,-1,-1}, {ECHO,EFB,-1}, {REV,RSIZE,-1} };
        for (int c = 0; c < 8; ++c)
        {
            const int count = fx[c][1] < 0 ? 1 : 2;
            for (int k = 0; k < count; ++k)
                put (fx[c][k], (int) card (c).getCentreX() - count * 42 + k * 84 + 8, (int) card (c).getY() + 164);
        }
        put (DRUNK, 420, 606); put (DSPEED, 512, 606);
        knobs[DRUNK].setSize (54, 54); knobs[DSPEED].setSize (54, 54);
        eTime.onClick = [this] { cycle (DTIME, 5); };
        eMode.onClick = [this] { cycle (EMODE, 3); };
        gDiv.onClick  = [this] { cycle (GDIV, 3); };
        eTime.setBounds ((int) card (6).getX() + 12, (int) card (6).getY() + 134, 70, 28);
        eMode.setBounds ((int) card (6).getX() + 88, (int) card (6).getY() + 134, 142, 28);
        gDiv.setBounds ((int) card (5).getX() + 60, (int) card (5).getY() + 134, 120, 28);
        tabSynth.setBounds (150, 16, 80, 34);
        tabFx.setBounds (236, 16, 70, 34);
        tabSynth.onClick = [this] { show_ (0); };
        tabFx.onClick = [this] { show_ (1); };
        prev.setBounds (330, 16, 40, 34);
        box.setBounds (376, 16, 280, 34);
        next.setBounds (662, 16, 40, 34);
        mode.setBounds (760, 16, 100, 34);
        osc.setBounds (868, 16, 116, 34);
        show_ (0);
        setSize (1000, 680);
        startTimerHz (30);
    }
    ~Editor() override { setLookAndFeel (nullptr); }

    void paint (juce::Graphics& g) override
    {
        if (cache.isNull())
        {
            cache = juce::Image (juce::Image::RGB, 1000, 680, true);
            juce::Graphics c (cache);
            drawStatic (c);
        }
        g.drawImageAt (cache, 0, 0);
        if (page == 0) paintSynth (g); else paintFx (g);
        g.setFont (txt (15)); g.setColour (bone);
        for (int i = 1; i < N; ++i)
            if (att[i] != nullptr && knobs[i].isVisible())
                g.drawText (names[i], knobs[i].getX() - 14, knobs[i].getBottom(), knobs[i].getWidth() + 28, 18, juce::Justification::centred);
    }
    void drawStatic (juce::Graphics& g)
    {
        g.drawImage (bg, getLocalBounds().toFloat());
        g.setColour (coal); g.fillRect (0, 0, 1000, 64);
        g.setColour (blood); g.fillRect (0, 64, 1000, 2);
        g.setFont (title (18)); g.drawText ("pelmenone", 10, 8, 140, 36, juce::Justification::left);
        g.setColour (bone); g.setFont (txt (18)); g.drawText ("v s t", 14, 42, 100, 18, juce::Justification::left);

        if (page == 1)
        {
            const char* n[] = { "CLIP", "FOLD", "CRUSH", "ALIEN RING", "WOBBLE", "STUTTER", "DELAY", "REVERB" };
            for (int c = 0; c < 8; ++c) panel (g, card (c), n[c]);
            panel (g, { 10, 582, 980, 90 }, "DRUNK PITCH");
            return;
        }
        const bool two = synth.get (OSC2) > .5f;
        panel (g, { 10, 74, 290, 252 }, "OSC A");
        panel (g, { 308, 74, 392, 252 }, two ? "OSC B" : "OSC B  (off)");
        panel (g, { 708, 74, 282, 252 }, "FILTER");
        panel (g, { 10, 334, 390, 200 }, "ENVELOPE");
        panel (g, { 408, 334, 292, 200 }, "PITCH");
        panel (g, { 708, 334, 282, 200 }, "OUTPUT");
        panel (g, { 10, 542, 980, 128 }, "FX RACK");

    }
    void paintSynth (juce::Graphics& g)
    {
        const bool two = synth.get (OSC2) > .5f;
        for (int d = 0; d < 2; ++d)
            graph (g, screen (d), d == 0 || two ? blood : juce::Colours::grey, 200, [&] (int i)
                   { return wave (i / 100.0, synth.get (d == 0 ? SH1 : SH2), synth.get (d == 0 ? WP1 : WP2)); });

        int start = (synth.scopePos.load() + 2048 - 1200) & 2047;
        for (int i = 0; i < 500; ++i, start = (start + 1) & 2047)
            if (synth.scope[start] <= 0 && synth.scope[(start + 1) & 2047] > 0) break;
        graph (g, { 720, 368, 258, 152 }, bone, 200, [&] (int i) { return synth.scope[(start + i * 3) & 2047]; });

        // график огибающей
        const float a = synth.get (ATT), d = synth.get (DEC), su = synth.get (SUS), r = synth.get (REL);
        const float k = 340.0f / (a + d + r + 1.5f), top = 366, bot = 428;
        juce::Path env;
        env.startNewSubPath (32, bot);
        env.lineTo (32 + a * k, top);
        env.lineTo (32 + (a + d) * k, bot - su * (bot - top));
        env.lineTo (32 + (a + d + 1.5f) * k, bot - su * (bot - top));
        env.lineTo (372, bot);
        g.setColour (blood); g.strokePath (env, juce::PathStrokeType (2.5f));

    }
    void paintFx (juce::Graphics& g)
    {
        for (int c = 0; c < 8; ++c)
        {
            auto r = card (c).reduced (12, 0).withTrimmedTop (34).withHeight (c == 5 || c == 6 ? 94.0f : 124.0f);
            const int amt[] = { CLIP, FOLD, CRUSH, RING, WOB, GATE, ECHO, REV };
            const float v = synth.get (amt[c]);
            graph (g, r, v > 0 ? blood : juce::Colours::grey, 160, [&] (int i) -> float
            {
                const float t = i / 160.0f, x = std::sin (t * 12.566f);
                if (c == 0) return juce::jlimit (-1.0f, 1.0f, x * (1 + v * 12)) * (.6f + .4f * v);
                if (c == 1) return std::sin (x * (1 + v * 7));
                if (c == 2) { const float q = 1 + v * v * 14; return std::sin (std::floor (t * 160 / q) * q / 160 * 12.566f); }
                if (c == 3) return x * (1 - v + v * std::sin (t * synth.get (RFREQ) * .05f));
                if (c == 4) return std::sin (t * 90) * (1 - v * (.5f + .45f * std::sin (t * synth.get (WRATE) * 3)));
                if (c == 5) return std::sin (t * 90) * (std::fmod (t * (2 << (int) synth.get (GDIV)), 1.0f) > .5f ? 1 - v : 1.0f);
                if (c == 6) { const int k = (int) (t * 5); const float fb = synth.get (EMODE) > 1.5f ? (k < 2 ? 1.0f : 0.0f) : std::pow (synth.get (EFB), (float) k);
                              return std::fmod (t * 5, 1.0f) < .2f ? std::sin (t * 300) * (k == 0 ? 1.0f : v * fb) : 0.0f; }
                return std::sin (t * 200) * std::exp (-t * (8 - 7 * synth.get (RSIZE))) * (.2f + .8f * v);
            });
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        for (int d = 0; d < 2 && page == 0; ++d)
        {
            auto r = screen (d);
            if (! r.contains (e.getMouseDownPosition().toFloat())) continue;
            synth.set (d == 0 ? WP1 : WP2, juce::jlimit (0.0f, 1.0f, (e.position.x - r.getX()) / r.getWidth()));
            synth.set (d == 0 ? SH1 : SH2, juce::jlimit (0.0f, 3.0f, 3 * (r.getBottom() - e.position.y) / r.getHeight()));
        }
    }
private:
    static juce::Rectangle<float> screen (int d) { return d == 0 ? juce::Rectangle<float> (20, 106, 270, 114) : juce::Rectangle<float> (318, 106, 372, 114); }
    void put (int i, int x, int y)
    {
        auto& k = knobs[i];
        k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.setPopupDisplayEnabled (true, true, this);
        addAndMakeVisible (k);
        att[i] = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (synth.state, ids[i], k);
        k.setBounds (x, y, 68, 68);
    }
    static void panel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& name)
    {
        g.setColour (coal.withAlpha (.86f)); g.fillRoundedRectangle (r, 5);
        g.setColour (juce::Colour (0xff6a5c5e)); g.drawRoundedRectangle (r, 5, 1);
        g.setColour (blood); g.fillRect (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 24.0f);
        g.setColour (bone); g.setFont (txt (18));
        g.drawText (name, r.withHeight (26).reduced (9, 0), juce::Justification::centredLeft);
    }
    template <class F> static void graph (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour col, int n, F f)
    {
        g.setColour (juce::Colours::black); g.fillRect (r);
        g.setColour (juce::Colour (0xff2b2426));
        for (int i = 1; i < 8; ++i) g.drawVerticalLine ((int) (r.getX() + i * r.getWidth() / 8), r.getY(), r.getBottom());
        g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());
        juce::Path p;
        for (int i = 0; i <= n; ++i)
        {
            const float x = r.getX() + r.getWidth() * i / n;
            const float y = r.getCentreY() - juce::jlimit (-1.0f, 1.0f, (float) f (i)) * r.getHeight() * .44f;
            if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
        }
        g.setColour (col); g.strokePath (p, juce::PathStrokeType (2.5f));
    }
    static juce::Rectangle<float> card (int c) { return { 10.0f + (c % 4) * 247.0f, 74.0f + (c / 4) * 253.0f, 239.0f, 246.0f }; }
    void cycle (int i, int count) { synth.set (i, (float) (((int) synth.get (i) + 1) % count)); }
    void show_ (int newPage)
    {
        page = newPage;
        for (int i = 1; i < N; ++i)
        {
            const bool isFx = i == FOLD || i == CRUSH || i == CLIP || i == RING || i == WOB || i == WRATE || i == GATE || i == ECHO
                           || i == REV || i == DRUNK || i >= EFB;
            knobs[i].setVisible (att[i] != nullptr && isFx == (page == 1));
        }
        eTime.setVisible (page == 1); eMode.setVisible (page == 1); gDiv.setVisible (page == 1);
        tabSynth.setColour (juce::TextButton::buttonColourId, page == 0 ? blood : coal);
        tabFx.setColour (juce::TextButton::buttonColourId, page == 1 ? blood : coal);
        cache = {};
        repaint();
    }
    // перерисовываем только то, что изменилось
    void timerCallback() override
    {
        const char* times[] = { "1/2", "1/4", "1/8 D", "1/8", "1/16" };
        const char* modes[] = { "NORMAL", "PING-PONG", "ONE SHOT" };
        const char* divs[]  = { "1/4", "1/8", "1/16" };
        mode.setButtonText (synth.get (MODE) < .5f ? "808" : "LEAD");
        osc.setButtonText (synth.get (OSC2) < .5f ? "1 OSC" : "2 OSC");
        eTime.setButtonText (times[(int) synth.get (DTIME)]);
        eMode.setButtonText (modes[(int) synth.get (EMODE)]);
        gDiv.setButtonText (divs[(int) synth.get (GDIV)]);
        float sum = 0;
        for (int i = 0; i < N; ++i) sum = sum * 1.013f + synth.get (i) / hi[i];
        if (sum != last) { last = sum; if (synth.get (OSC2) != lastOsc) { lastOsc = synth.get (OSC2); cache = {}; } repaint(); }
        else if (page == 0) repaint (720, 368, 258, 152);
    }
    SoftBoom& synth;
    Look look;
    juce::Image bg = juce::ImageCache::getFromMemory (BinaryData::bg_jpg, BinaryData::bg_jpgSize);
    juce::ComboBox box;
    juce::TextButton prev { "<" }, next { ">" }, mode, osc, tabSynth { "SYNTH" }, tabFx { "FX" }, eTime, eMode, gDiv;
    juce::Image cache;
    int page = 0;
    float last = -1, lastOsc = -1;
    juce::Slider knobs[N];
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att[N];
};

juce::AudioProcessorEditor* SoftBoom::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SoftBoom(); }
