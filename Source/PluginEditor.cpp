#include "PluginEditor.h"

using namespace juce;
namespace m = ds::aluMetrics;

//==============================================================================
// Mulde mit gecachtem Grund (wie pb::Display im FH Kit)

void WellDisplay::setLook (bool isDark, Colour pluginColour)
{
    if (isDark == dark && pluginColour == lookColour && background.isValid())
        return;
    dark = isDark;
    lookColour = pluginColour;
    background = {};
    repaint();
}

void WellDisplay::paint (Graphics& g)
{
    const auto& t = theme();
    const auto well = getLocalBounds().toFloat();
    const float radius = m::displayRadius;
    const float scale = ds::alu::pixelScale (g);

    if (background.isNull() || cachedScale != scale)
    {
        const int w = roundToInt ((float) getWidth() * scale), h = roundToInt ((float) getHeight() * scale);
        background = Image (Image::ARGB, jmax (1, w), jmax (1, h), true);
        overlay = Image (Image::ARGB, jmax (1, w), jmax (1, h), true);
        {
            Graphics bg (background);
            bg.addTransform (AffineTransform::scale (scale));
            ds::alu::drawWellBase (bg, well, radius, t);
            Path clip;
            clip.addRoundedRectangle (well, radius);
            bg.reduceClipRegion (clip);
            paintBackground (bg, well, t, lookColour);
        }
        {
            Graphics ov (overlay);
            ov.addTransform (AffineTransform::scale (scale));
            ds::alu::drawWellOverlay (ov, well, radius, t);
            ds::alu::drawGlass (ov, well, radius);
        }
        cachedScale = scale;
    }

    g.setOpacity (1.0f);
    g.drawImage (background, well);
    {
        Graphics::ScopedSaveState s (g);
        Path clip;
        clip.addRoundedRectangle (well, radius);
        g.reduceClipRegion (clip);
        paintContent (g, well, t, lookColour);
    }
    g.setOpacity (1.0f);
    g.drawImage (overlay, well);
}

//==============================================================================
Rectangle<float> SpectrumView::plotArea() const
{
    // 8 px Innenabstand, unten Platz für die Frequenz-Beschriftung, oben für die Legende
    return getLocalBounds().toFloat().reduced (8.0f, 0.0f).withTrimmedTop (24.0f).withTrimmedBottom (18.0f);
}

float SpectrumView::xForFrequency (float freq) const
{
    const auto b = plotArea();
    const auto norm = std::log (freq / minFreq) / std::log (maxFreq / minFreq);
    return b.getX() + b.getWidth() * jlimit (0.0f, 1.0f, norm);
}

float SpectrumView::yForDb (float db) const
{
    const auto b = plotArea();
    return jmap (jlimit (minDb, maxDb, db), minDb, maxDb, b.getBottom(), b.getY());
}

void SpectrumView::update()
{
    if (demo)
        return;

    processor.copySpectra (rawIn, rawOut, rawNoise);
    fftSize = processor.getFftSize();
    sampleRate = processor.getProcessingSampleRate() > 0.0 ? processor.getProcessingSampleRate() : 44100.0;

    if (fftSize <= 0 || rawIn.empty())
        return;

    // Amplitude -> dBFS: Summe des sqrt-Hann-Fensters ~ fftSize * 2/pi
    const float norm = 2.0f / ((float) fftSize * 2.0f / MathConstants<float>::pi);

    const auto convert = [norm] (const std::vector<float>& raw, std::vector<float>& db, bool smooth)
    {
        if (db.size() != raw.size())
            db.assign (raw.size(), minDb);

        for (size_t k = 0; k < raw.size(); ++k)
        {
            const float value = Decibels::gainToDecibels (raw[k] * norm, minDb);
            db[k] = smooth ? (value > db[k] ? value : db[k] * 0.85f + value * 0.15f) : value;
        }
    };

    convert (rawIn, dbIn, true);
    convert (rawOut, dbOut, true);
    convert (rawNoise, dbNoise, false);
    repaint();
}

void SpectrumView::fillDemo()
{
    demo = true;
    fftSize = 1024;
    sampleRate = 48000.0;
    const size_t bins = (size_t) fftSize / 2 + 1;
    dbIn.resize (bins);
    dbOut.resize (bins);
    dbNoise.resize (bins);

    Random rng (3);
    for (size_t k = 0; k < bins; ++k)
    {
        const float f = (float) k * (float) sampleRate / (float) fftSize;
        const float octave = std::log2 (jmax (40.0f, f) / 200.0f);
        // Rauschen: leicht fallend, mit etwas Brumm bei 50/100 Hz
        const float noise = -92.0f - 3.0f * octave + (std::abs (f - 100.0f) < 30.0f ? 8.0f : 0.0f);
        // Stimme: Grundton + Obertöne um 200 Hz-3 kHz, darüber abfallend
        const float harmonic = 0.5f + 0.5f * std::cos (MathConstants<float>::twoPi * f / 210.0f);
        const float voice = -48.0f - 7.0f * std::abs (octave - 1.0f) - 14.0f * (1.0f - harmonic) + rng.nextFloat() * 4.0f;
        const float in = jmax (voice, noise + rng.nextFloat() * 5.0f);
        dbNoise[k] = noise;
        dbIn[k] = in;
        dbOut[k] = in > noise + 10.0f ? in - 0.5f : jmin (in, noise) - 18.0f - rng.nextFloat() * 4.0f;
    }
    repaint();
}

Path SpectrumView::makePath (const std::vector<float>& dbValues, bool closed) const
{
    Path p;
    bool started = false;
    const float bottom = plotArea().getBottom() + 1.0f;

    for (size_t k = 1; k < dbValues.size(); ++k)
    {
        const auto freq = (float) (k * sampleRate / fftSize);
        if (freq < minFreq || freq > maxFreq)
            continue;

        const float x = xForFrequency (freq), y = yForDb (dbValues[k]);

        if (! started)
        {
            if (closed) { p.startNewSubPath (x, bottom); p.lineTo (x, y); }
            else          p.startNewSubPath (x, y);
            started = true;
        }
        else
        {
            p.lineTo (x, y);
        }
    }

    if (closed && started)
    {
        p.lineTo (p.getCurrentPosition().x, bottom);
        p.closeSubPath();
    }

    return p;
}

void SpectrumView::paintBackground (Graphics& g, Rectangle<float> well, const ds::AluTheme& t, Colour pc)
{
    const auto b = plotArea();

    // Raster: Frequenz-Hauptlinien 100 Hz / 1 kHz / 10 kHz, Pegel alle 20 dB
    g.setFont (ds::alu::scaleFont());
    for (auto f : { 100.0f, 1000.0f, 10000.0f })
    {
        const auto x = xForFrequency (f);
        g.setColour (t.gridStrong);
        g.fillRect (Rectangle<float> (x, b.getY(), 1.0f, b.getHeight()));
        g.setColour (t.scale);
        g.drawText (f >= 1000.0f ? String ((int) (f / 1000.0f)) + " kHz" : String ((int) f) + " Hz",
                    Rectangle<float> (x + 4.0f, b.getBottom() + 2.0f, 50.0f, 13.0f), Justification::centredLeft, false);
    }

    for (auto db : { -100.0f, -80.0f, -60.0f, -40.0f })
    {
        const auto y = yForDb (db);
        g.setColour (t.grid);
        g.fillRect (Rectangle<float> (b.getX(), y, b.getWidth(), 1.0f));
        g.setColour (t.scale);
        g.drawText (ds::alu::withRealMinus (String ((int) db)) + " dB", Rectangle<float> (b.getX() + 4.0f, y - 14.0f, 60.0f, 13.0f),
                    Justification::centredLeft, false);
    }

    // Legende oben rechts
    auto legend = well.reduced (12.0f, 0.0f).withTrimmedTop (6.0f).withHeight (14.0f);
    g.setFont (ds::alu::font (10.0f));
    for (auto [key, colour, line] : { std::tuple<const char*, Colour, bool> { "label.output", pc, true },
                                      std::tuple<const char*, Colour, bool> { "label.input", t.readout.withAlpha (0.30f), true },
                                      std::tuple<const char*, Colour, bool> { "label.noiseProfile", pc.withAlpha (0.35f), false } })
    {
        const auto label = ds::alu::upper (pb::tr (key));
        const auto w = GlyphArrangement::getStringWidth (g.getCurrentFont(), label);
        g.setColour (t.scale);
        g.drawText (label, legend.removeFromRight (w + 2.0f), Justification::centredRight, false);
        auto swatch = legend.removeFromRight (18.0f);
        g.setColour (colour);
        if (line) g.fillRoundedRectangle (swatch.withSizeKeepingCentre (12.0f, 2.0f), 1.0f);
        else      g.fillRoundedRectangle (swatch.withSizeKeepingCentre (10.0f, 8.0f), 2.0f);
        legend.removeFromRight (14.0f);
    }
}

void SpectrumView::paintContent (Graphics& g, Rectangle<float>, const ds::AluTheme& t, Colour pc)
{
    if (dbIn.empty())
        return;

    Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plotArea().withTrimmedTop (-2.0f).toNearestInt());

    // Rauschprofil: Fläche pc 18 % (das, was entfernt wird)
    if ((demo || processor.hasProfile()) && ! dbNoise.empty())
    {
        g.setColour (pc.withAlpha (0.18f));
        g.fillPath (makePath (dbNoise, true));
    }

    // Eingang: Referenz, dünn und hell
    g.setColour (t.readout.withAlpha (0.30f));   // Eingang weiß 30 % (7b)
    g.strokePath (makePath (dbIn, false), PathStrokeType (1.0f));

    // Ausgang: Kurve in pc mit Glow
    ds::alu::strokeGlow (g, makePath (dbOut, false), pc, 2.0f, 2.2f);
}

//==============================================================================
void StatusWell::set (const String& newText, bool ledOn, float newProgress)
{
    if (newText == text && ledOn == led && std::abs (newProgress - progress) < 0.002f)
        return;
    text = newText;
    led = ledOn;
    progress = newProgress;
    repaint();
}

void StatusWell::paint (Graphics& g)
{
    const auto& t = ds::AluTheme::get (dark);
    const auto pc = lookColour;
    const auto r = getLocalBounds().toFloat();
    ds::alu::drawWellBase (g, r, 6.0f, t);

    // Lern-Fortschritt als Fläche in pc
    if (progress >= 0.0f)
    {
        g.setColour (pc.withAlpha (0.22f));
        g.fillRoundedRectangle (r.withWidth (r.getWidth() * jlimit (0.0f, 1.0f, progress)), 6.0f);
    }

    ds::alu::drawLed (g, { r.getX() + 16.0f, r.getCentreY() }, led, pc, t);
    g.setFont (ds::alu::font (13.0f, ds::Weight::medium));
    g.setColour (t.readout);
    g.drawText (text, r.withTrimmedLeft (30.0f).withTrimmedRight (10.0f), Justification::centredLeft, true);

    ds::alu::drawWellOverlay (g, r, 6.0f, t);
}

//==============================================================================
VocalDenoiseEditor::VocalDenoiseEditor (VocalDenoiseProcessor& p)
    : AudioProcessorEditor (&p), processor (p), spectrum (p)
{
    // Designschema Alu v2: gebürstete Platte, Plugin-Farbe nur auf dunklem Grund, Hell/Dunkel wie Windows
    lookAndFeel.setPluginColour (pluginColour());
    setLookAndFeel (&lookAndFeel);
    lookAndFeel.onThemeChanged = [this] { themeChanged(); };
    tooltips.setLookAndFeel (&lookAndFeel);

    learnButton.onClick = [this]
    {
        if (processor.isLearning())
            processor.cancelLearning();
        else
            processor.startLearning();
    };

    pb::setTextKey (clearButton, "label.clearProfile");
    clearButton.onClick = [this] { processor.clearProfile(); };

    for (auto* b : { &learnButton, &clearButton })
    {
        b->setWantsKeyboardFocus (true);
        b->setMouseClickGrabsKeyboardFocus (false);
    }

    // Reglerzeile (7b): Bauteil je Parameter mit Tooltip (Wörterbuch Strings.cpp)
    using W = vocal::AluParamControl::Widget;
    const auto add = [this] (const char* id, W widget, const char* tip)
    {
        auto* c = controls.add (new vocal::AluParamControl (processor.params, id, widget));
        if (auto* s = c->getSlider())
            pb::setTooltipKey (*s, tip);
        else
            pb::setTooltipKey (*c, tip);
        addAndMakeVisible (c);
        return c;
    };
    row.push_back ({ { add ("strength", W::knob, "tip.strength") } });
    row.push_back ({ { add ("reduction", W::knob, "tip.reduction") } });
    row.push_back ({ { add ("smoothing", W::mini, "tip.smoothing") } });
    row.push_back ({ { add ("quality", W::switcher, "tip.quality") } });
    auto* listen = add ("listen", W::flatKey, "tip.listen");
    auto* autoLearn = add ("autolearn", W::flatKey, "tip.autolearn");
    row.push_back ({ { listen, autoLearn } });

    for (auto* c : std::initializer_list<Component*> { &status, &learnButton, &clearButton, &spectrum, &presetBar })
        addAndMakeVisible (c);

    // Regler-Textboxen mit dem Alu-LookAndFeel neu anlegen (JUCE erzeugt sie beim setTextBoxStyle noch mit dem
    // Standard-LookAndFeel, bevor der Regler am Editor hängt)
    sendLookAndFeelChange();

    // Anfangsfokus beim Editor selbst, damit der Fokusring erst mit der Tab-Taste erscheint
    setWantsKeyboardFocus (true);
    themeChanged();

    // Nur für Editor-Bilder ohne DAW (VD_DEMO=1): Spektren und Rauschprofil vorbelegen
    if (SystemStats::getEnvironmentVariable ("VD_DEMO", {}).isNotEmpty())
        spectrum.fillDemo();

    // Nur für Editor-Bilder ohne DAW: PB_DEMO_PRESET=N lädt Programm N (0 = Standard)
    if (const auto demoPreset = SystemStats::getEnvironmentVariable ("PB_DEMO_PRESET", {}); demoPreset.isNotEmpty())
        processor.setCurrentProgram (demoPreset.getIntValue());

    setSize (720, 400);
    timerCallback();
    startTimerHz (30);
}

VocalDenoiseEditor::~VocalDenoiseEditor()
{
    stopTimer();
    controls.clear();
    tooltips.setLookAndFeel (nullptr);
    setLookAndFeel (nullptr);
}

void VocalDenoiseEditor::languageChanged()
{
    // Beschriftungen, Tooltips und Auswahl neu; applyLanguage ruft resized() für alle (Mulden zeichnen ihren Grund neu).
    // Lern-Knopf und Statuszeile setzt der Timer ohnehin laufend.
    for (auto* c : controls)
        c->updateTexts();
    pb::applyLanguage (*this);
    timerCallback();
    resized();
    repaint();
}

void VocalDenoiseEditor::themeChanged()
{
    spectrum.setLook (lookAndFeel.isDark(), lookAndFeel.getPluginColour());
    status.setLook (lookAndFeel.isDark(), lookAndFeel.getPluginColour());
    repaint();
}

void VocalDenoiseEditor::timerCallback()
{
    const bool learning = processor.isLearning();
    const bool hasProfile = processor.hasProfile() || spectrum.isDemo();

    if (learning)
    {
        const auto progress = processor.getLearningProgress();
        learnButton.setButtonText (pb::tr ("label.learning", roundToInt (progress * 100.0f)));
        status.set (pb::tr ("status.learning"), false, progress);
    }
    else
    {
        learnButton.setButtonText (pb::tr (hasProfile ? "label.relearn" : "label.learn"));

        if (hasProfile)
            status.set (pb::tr ("status.active"), true, -1.0f);
        else
            status.set (pb::tr ("status.noProfile"), false, -1.0f);
    }

    clearButton.setEnabled (hasProfile && ! learning);

    const auto sr = processor.getProcessingSampleRate();
    const auto text = sr > 0.0 ? String (processor.getLatencySamples() * 1000.0 / sr, 1) + " ms" : String ("0 ms");
    if (text != latencyText)
    {
        latencyText = text;
        repaint (getLocalBounds().removeFromTop (m::headerH));
    }

    spectrum.update();
}

float VocalDenoiseEditor::paintHeadExtras (Graphics* g) const
{
    // Kein Bypass in diesem Plugin: "LATENZ" + Mulde 52 x 20 am rechten Rand (§6.12)
    const auto caption = compactLatency ? String() : pb::tr ("kit.latency");
    const float right = (float) (getWidth() - m::margin);
    if (g == nullptr)
        return right - vocal::headReadoutWidth ((float) m::latencyReadoutW, caption);
    return vocal::drawHeadReadout (*g, right, (float) m::latencyReadoutW, caption, latencyText, lookAndFeel.theme());
}

void VocalDenoiseEditor::paint (Graphics& g)
{
    vocal::paintHead (g, lookAndFeel, getLocalBounds(), "Vocal Denoise");
    paintHeadExtras (&g);
}

void VocalDenoiseEditor::resized()
{
    const int w = getWidth(), h = getHeight();
    const int available = w - 2 * m::margin;

    // Kopf (§6.1): Preset-Leiste mittig im freien Platz zwischen Name und Latenz, Feld nach Fensterbreite
    compactLatency = w < m::compactLatencyBelow;
    {
        const int left = m::margin + (int) m::tagW + m::headGap + (int) std::ceil (vocal::headTitleWidth ("Vocal Denoise")) + m::headGap;
        const int right = (int) paintHeadExtras (nullptr) - m::headGap;
        const int arrows = 2 * (m::presetArrowW + 4);
        const int field = jlimit (60, m::presetFieldW (w), right - left - arrows);
        const int barW = arrows + field;
        const int x = jmax (left, left + (right - left - barW) / 2);
        presetBar.setBounds (x - ds::AluLookAndFeel::insetSide, 0, barW + 2 * ds::AluLookAndFeel::insetSide, m::headerH);
    }

    // Oberer Block (7b): Statuszeile (Mulde 28 px) und Textknöpfe (erhaben 30 px) unter der Naht
    int y = m::headerH + m::displayGapTop;
    status.setBounds (m::margin, y, available, 28);
    y += 28 + 10;

    auto buttons = Rectangle<int> (m::margin, y, available, 30);
    clearButton.setBounds (ds::AluLookAndFeel::boundsForRaised (buttons.removeFromRight (140)));
    buttons.removeFromRight (10);
    learnButton.setBounds (ds::AluLookAndFeel::boundsForRaised (buttons));
    y += 30 + m::displayGapTop;

    // Reglerzeile 118 px, 16 px über dem unteren Rand; dazwischen das Spektrum
    const int rowTop = h - m::margin - m::rowH;
    spectrum.setBounds (m::margin, y, available, rowTop - m::displayGapBottom - y);

    vocal::layoutRow (row, m::margin, available, rowTop);
}
