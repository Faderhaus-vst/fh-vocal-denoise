#include "SpectralDenoiser.h"

using namespace juce;

//==============================================================================
SpectralDenoiser::Profile SpectralDenoiser::Profile::remappedTo (int newFftSize, double newSampleRate) const
{
    Profile result;
    result.fftSize = newFftSize;
    result.sampleRate = newSampleRate;

    const int newBins = newFftSize / 2 + 1;
    result.magnitudes.assign ((size_t) newBins, 0.0f);

    if (! isValid())
        return {};

    if (newFftSize == fftSize && std::abs (newSampleRate - sampleRate) < 0.5)
        return *this;

    // Rauschamplitude eines Bandes wächst mit sqrt(Fensterenergie) ~ sqrt(fftSize)
    const auto scale = (float) std::sqrt ((double) newFftSize / (double) fftSize);
    const int oldBins = (int) magnitudes.size();

    for (int k = 0; k < newBins; ++k)
    {
        const double freq = k * newSampleRate / newFftSize;
        const double pos = jlimit (0.0, (double) (oldBins - 1), freq * fftSize / sampleRate);
        const int i0 = (int) pos;
        const int i1 = jmin (i0 + 1, oldBins - 1);
        const auto frac = (float) (pos - i0);
        result.magnitudes[(size_t) k] = scale * (magnitudes[(size_t) i0] * (1.0f - frac) + magnitudes[(size_t) i1] * frac);
    }

    return result;
}

//==============================================================================
void SpectralDenoiser::prepare (double newSampleRate, int newFftOrder)
{
    sampleRate = newSampleRate;
    fftOrder = newFftOrder;
    fftSize = 1 << fftOrder;
    hopSize = fftSize / 4;
    numBins = fftSize / 2 + 1;

    fft = std::make_unique<dsp::FFT> (fftOrder);

    // sqrt-Hann (periodisch) für Analyse und Synthese: zusammen ein Hann-Fenster.
    // Bei 75 % Überlappung summieren sich Hann-Fenster zu 2 -> Skalierung 0,5.
    window.resize ((size_t) fftSize);
    for (int i = 0; i < fftSize; ++i)
        window[(size_t) i] = (float) std::sqrt (0.5 - 0.5 * std::cos (MathConstants<double>::twoPi * i / fftSize));

    olaScale = (float) hopSize / (float) (fftSize / 2);

    inFifo.assign ((size_t) fftSize, 0.0f);
    outFifo.assign ((size_t) hopSize, 0.0f);
    outAccum.assign ((size_t) fftSize, 0.0f);
    fftData.assign ((size_t) fftSize * 2, 0.0f);

    for (auto* v : { &magnitudes, &smoothedPower, &gains, &smoothedGains, &tempGains, &activeProfile, &learnAccumulator,
                     &publishedProfile, &vizInput, &vizOutput, &vizNoise })
        v->assign ((size_t) numBins, 0.0f);

    delayFrames = jmax (1, (int) std::ceil (relearnGuardSeconds * sampleRate / hopSize));
    relearnPower.assign ((size_t) numBins, 0.0f);
    relearnDelay.assign ((size_t) (delayFrames * numBins), 0.0f);
    relearnSynced = false;

    {
        const SpinLock::ScopedLockType sl (pendingLock);
        pendingProfile.assign ((size_t) numBins, 0.0f);
    }

    profileActive = false;
    pendingAvailable = false;
    learning = false;
    learningRequested = false;
    reset();
}

void SpectralDenoiser::reset()
{
    std::fill (inFifo.begin(), inFifo.end(), 0.0f);
    std::fill (outFifo.begin(), outFifo.end(), 0.0f);
    std::fill (outAccum.begin(), outAccum.end(), 0.0f);
    std::fill (smoothedGains.begin(), smoothedGains.end(), 1.0f);
    rover = fftSize - hopSize; // Füllstand des Eingangspuffers (nicht die Latenz)
    std::fill (smoothedPower.begin(), smoothedPower.end(), 0.0f);
}

//==============================================================================
void SpectralDenoiser::process (float* samples, int numSamples, const Settings& settings) noexcept
{
    if (fft == nullptr)
        return;

    const int latency = fftSize - hopSize; // Versatz im Puffer

    for (int i = 0; i < numSamples; ++i)
    {
        inFifo[(size_t) rover] = samples[i];
        samples[i] = outFifo[(size_t) (rover - latency)];

        if (++rover >= fftSize)
        {
            rover = latency;
            processFrame (settings);

            // ältere Samples nach vorne schieben, Platz für den nächsten Hop
            std::copy (inFifo.begin() + hopSize, inFifo.end(), inFifo.begin());
        }
    }
}

void SpectralDenoiser::processFrame (const Settings& settings) noexcept
{
    takePendingProfile();

    // --- Analyse ---
    for (int i = 0; i < fftSize; ++i)
        fftData[(size_t) i] = inFifo[(size_t) i] * window[(size_t) i];

    std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
    fft->performRealOnlyForwardTransform (fftData.data(), true);

    for (int k = 0; k < numBins; ++k)
    {
        const auto re = fftData[(size_t) (2 * k)], im = fftData[(size_t) (2 * k + 1)];
        magnitudes[(size_t) k] = std::sqrt (re * re + im * im);
    }

    // --- Lernen ---
    if (learningRequested.exchange (false))
    {
        std::fill (learnAccumulator.begin(), learnAccumulator.end(), 0.0f);
        learnedFrames = 0;
        learning = true;
    }

    if (learning.load())
    {
        for (int k = 0; k < numBins; ++k)
            learnAccumulator[(size_t) k] += magnitudes[(size_t) k] * magnitudes[(size_t) k]; // Leistung

        if (++learnedFrames >= learnTargetFrames.load())
        {
            const auto n = (float) learnedFrames.load();

            for (int k = 0; k < numBins; ++k)
                activeProfile[(size_t) k] = std::sqrt (learnAccumulator[(size_t) k] / n); // RMS-Amplitude

            std::fill (smoothedGains.begin(), smoothedGains.end(), 1.0f);
            profileActive = true;
            learning = false;
            relearnSynced = false;
            publishPending = true;
        }
    }

    if (publishPending.load())
    {
        const SpinLock::ScopedTryLockType sl (publishedLock);

        if (sl.isLocked())
        {
            std::copy (activeProfile.begin(), activeProfile.end(), publishedProfile.begin());
            publishPending = false;
        }
    }

    // --- Dämpfung pro Band berechnen ---
    const bool active = profileActive.load() && ! learning.load();

    if (active)
    {
        const float alpha2 = settings.strength * settings.strength;
        const float floorGain = Decibels::decibelsToGain (-jmax (0.0f, settings.maxReductionDb));

        // Zeitliche Glättung: schnelles Öffnen (Sprache kommt), einstellbares Schließen
        const double hopSeconds = hopSize / sampleRate;
        const auto attackCoef  = (float) std::exp (-hopSeconds / 0.002);
        const auto releaseTau  = 0.005 * std::pow (40.0, (double) jlimit (0.0f, 1.0f, settings.smoothing));
        const auto releaseCoef = (float) std::exp (-hopSeconds / releaseTau);

        // Leistung pro Band kurz glätten (~10 ms): Rauschen schwankt von Fenster zu Fenster stark,
        // ohne Glättung würden zufällige Spitzen die Dämpfung öffnen und Restrauschen durchlassen.
        const auto powerCoef = (float) std::exp (-hopSeconds / 0.010);

        for (int k = 0; k < numBins; ++k)
        {
            const float mag = magnitudes[(size_t) k];
            float& power = smoothedPower[(size_t) k];
            power = mag * mag + powerCoef * (power - mag * mag);

            const float noise = activeProfile[(size_t) k];
            const float ratio = (noise * noise * alpha2) / jmax (power, 1.0e-20f);
            gains[(size_t) k] = jmax (floorGain, std::sqrt (jmax (0.0f, 1.0f - ratio)));
        }

        if (settings.autoRelearn)
            relearnInPauses();

        // Glättung über Nachbarbänder
        for (int k = 0; k < numBins; ++k)
        {
            const float left  = gains[(size_t) jmax (0, k - 1)];
            const float right = gains[(size_t) jmin (numBins - 1, k + 1)];
            tempGains[(size_t) k] = 0.25f * left + 0.5f * gains[(size_t) k] + 0.25f * right;
        }

        for (int k = 0; k < numBins; ++k)
        {
            const float target = tempGains[(size_t) k];
            float& g = smoothedGains[(size_t) k];
            const float coef = target > g ? attackCoef : releaseCoef;
            g = target + coef * (g - target);
            g = jlimit (floorGain, 1.0f, g);

            const float factor = settings.listenToRemoved ? (1.0f - g) : g;
            fftData[(size_t) (2 * k)]     *= factor;
            fftData[(size_t) (2 * k + 1)] *= factor;
        }
    }
    else if (settings.listenToRemoved)
    {
        // Ohne Profil wird nichts entfernt -> Stille
        std::fill (fftData.begin(), fftData.end(), 0.0f);
    }

    // --- Anzeige ---
    {
        const SpinLock::ScopedTryLockType sl (vizLock);

        if (sl.isLocked())
        {
            for (int k = 0; k < numBins; ++k)
            {
                vizInput[(size_t) k]  = magnitudes[(size_t) k];
                vizOutput[(size_t) k] = active ? magnitudes[(size_t) k] * smoothedGains[(size_t) k] : magnitudes[(size_t) k];
                vizNoise[(size_t) k]  = profileActive.load() ? activeProfile[(size_t) k] * settings.strength : 0.0f;
            }
        }
    }

    // --- Synthese (Overlap-Add) ---
    fft->performRealOnlyInverseTransform (fftData.data());

    for (int i = 0; i < fftSize; ++i)
        outAccum[(size_t) i] += fftData[(size_t) i] * window[(size_t) i] * olaScale;

    std::copy (outAccum.begin(), outAccum.begin() + hopSize, outFifo.begin());
    std::copy (outAccum.begin() + hopSize, outAccum.end(), outAccum.begin());
    std::fill (outAccum.end() - hopSize, outAccum.end(), 0.0f);
}

//==============================================================================
void SpectralDenoiser::relearnInPauses() noexcept
{
    if (! relearnSynced)
    {
        for (int k = 0; k < numBins; ++k)
            relearnPower[(size_t) k] = activeProfile[(size_t) k] * activeProfile[(size_t) k];
        quietFrames = delayCount = delayHead = 0;
        relearnSynced = true;
    }

    // Klingt dieses Fenster wie das gelernte Rauschen? Gesamtleistung höchstens 10 dB daneben und
    // kein Band (geglättet) mehr als 10 dB über dem auf diese Leistung skalierten Profil
    double framePower = 0.0, noisePower = 0.0;
    for (int k = 0; k < numBins; ++k)
    {
        framePower += (double) magnitudes[(size_t) k] * magnitudes[(size_t) k];
        noisePower += relearnPower[(size_t) k];
    }
    const double r = framePower / jmax (noisePower, 1.0e-30);
    bool noiseLike = r > 0.1 && r < 10.0;
    if (noiseLike)
    {
        const auto limit = (float) (10.0 * r);
        int excess = 0;
        for (int k = 0; k < numBins; ++k)
            if (smoothedPower[(size_t) k] > limit * relearnPower[(size_t) k])
                ++excess;
        noiseLike = excess <= numBins / 100;
    }

    if (! noiseLike)
    {
        // Stimme (oder etwas anderes): Pause vorbei, auch die Fenster kurz davor verwerfen
        if (quietFrames > (int) std::lround (relearnQuietSeconds * sampleRate / hopSize))
            publishPending = true;   // letzten Stand fürs Speichern im Projekt
        quietFrames = delayCount = delayHead = 0;
        return;
    }

    float* slot = relearnDelay.data() + (size_t) delayHead * (size_t) numBins;
    const int quietNeeded = (int) std::lround (relearnQuietSeconds * sampleRate / hopSize);

    // Ältestes Fenster aus dem Verzögerungspuffer übernehmen, wenn die Pause lange genug dauert
    if (delayCount == delayFrames && quietFrames >= quietNeeded)
    {
        const auto a = (float) (1.0 - std::exp (-(double) hopSize / sampleRate / relearnSeconds));
        for (int k = 0; k < numBins; ++k)
        {
            float& p = relearnPower[(size_t) k];
            p += a * (slot[k] - p);
            activeProfile[(size_t) k] = std::sqrt (p);
        }

        if (--publishCountdown <= 0)
        {
            publishPending = true;   // gespeichertes Profil (Projekt) folgt etwa 4-mal pro Sekunde
            publishCountdown = jmax (1, (int) (0.25 * sampleRate / hopSize));
        }
    }

    for (int k = 0; k < numBins; ++k)
        slot[k] = magnitudes[(size_t) k] * magnitudes[(size_t) k];
    delayHead = (delayHead + 1) % delayFrames;
    delayCount = jmin (delayFrames, delayCount + 1);
    ++quietFrames;
}

//==============================================================================
void SpectralDenoiser::takePendingProfile() noexcept
{
    if (! pendingAvailable.load())
        return;

    const SpinLock::ScopedTryLockType sl (pendingLock);

    if (! sl.isLocked())
        return; // nächster Frame

    if (pendingIsClear)
    {
        profileActive = false;
    }
    else
    {
        std::copy (pendingProfile.begin(), pendingProfile.end(), activeProfile.begin());
        relearnSynced = false;
        std::fill (smoothedGains.begin(), smoothedGains.end(), 1.0f);
        profileActive = true;
    }

    pendingAvailable = false;
}

void SpectralDenoiser::startLearning (double seconds)
{
    learnTargetFrames = jmax (1, (int) std::round (seconds * sampleRate / hopSize));
    learnedFrames = 0;
    learningRequested = true;
}

void SpectralDenoiser::cancelLearning()
{
    learningRequested = false;
    learning = false;
}

float SpectralDenoiser::getLearningProgress() const noexcept
{
    if (! isLearning())
        return 0.0f;

    return jlimit (0.0f, 1.0f, (float) learnedFrames.load() / (float) jmax (1, learnTargetFrames.load()));
}

SpectralDenoiser::Profile SpectralDenoiser::getProfile() const
{
    Profile p;

    if (! profileActive.load())
        return p;

    const SpinLock::ScopedLockType sl (publishedLock);
    p.magnitudes = publishedProfile;
    p.fftSize = fftSize;
    p.sampleRate = sampleRate;
    return p;
}

void SpectralDenoiser::setProfile (const Profile& profile)
{
    if (! profile.isValid())
    {
        clearProfile();
        return;
    }

    const auto mapped = profile.remappedTo (fftSize, sampleRate);

    {
        const SpinLock::ScopedLockType sl (pendingLock);
        std::copy (mapped.magnitudes.begin(), mapped.magnitudes.end(), pendingProfile.begin());
        pendingIsClear = false;
    }

    {
        const SpinLock::ScopedLockType sl (publishedLock);
        std::copy (mapped.magnitudes.begin(), mapped.magnitudes.end(), publishedProfile.begin());
    }

    pendingAvailable = true;
    profileActive = true; // für hasProfile() sofort sichtbar; Audio übernimmt beim nächsten Frame
}

void SpectralDenoiser::clearProfile()
{
    {
        const SpinLock::ScopedLockType sl (pendingLock);
        pendingIsClear = true;
    }

    pendingAvailable = true;
    profileActive = false;
}

void SpectralDenoiser::copySpectra (std::vector<float>& input, std::vector<float>& output, std::vector<float>& noise) const
{
    const SpinLock::ScopedLockType sl (vizLock);
    input = vizInput;
    output = vizOutput;
    noise = vizNoise;
}
