// Messprogramm für den DSP-Kern von Vocal Denoise.
// Aufruf: DenoiseTest.exe  -> gibt Messwerte aus, Exit-Code 0 = alle Prüfungen bestanden.

#include <juce_dsp/juce_dsp.h>
#include "../Source/SpectralDenoiser.h"

#include <cstdio>

using namespace juce;

namespace
{
    double rms (const std::vector<float>& v, size_t start, size_t length)
    {
        double sum = 0.0;
        for (size_t i = start; i < start + length && i < v.size(); ++i)
            sum += (double) v[i] * v[i];
        return std::sqrt (sum / (double) jmax ((size_t) 1, length));
    }

    double toDb (double x) { return 20.0 * std::log10 (jmax (x, 1.0e-12)); }

    void processInBlocks (SpectralDenoiser& d, std::vector<float>& data, const SpectralDenoiser::Settings& s)
    {
        // absichtlich ungerade, wechselnde Blockgrößen wie in einem echten Host
        const int sizes[] = { 437, 128, 512, 61, 1024, 300 };
        size_t pos = 0;
        for (int i = 0; pos < data.size(); ++i)
        {
            const auto n = jmin ((size_t) sizes[i % 6], data.size() - pos);
            d.process (data.data() + pos, (int) n, s);
            pos += n;
        }
    }

    /** Mikrofon-Grundrauschen: leicht gefärbtes Rauschen + etwas Netzbrummen. */
    std::vector<float> makeMicNoise (double sr, size_t length, double levelDb)
    {
        Random rng (42);
        std::vector<float> n (length);
        float lp = 0.0f;
        for (size_t i = 0; i < length; ++i)
        {
            const float white = rng.nextFloat() * 2.0f - 1.0f;
            lp = 0.85f * lp + 0.15f * white;                          // etwas mehr Tiefen
            const float hum = 0.15f * (float) std::sin (MathConstants<double>::twoPi * 50.0 * (double) i / sr);
            n[i] = 0.6f * white + 0.8f * lp + hum;
        }

        const auto gain = (float) (Decibels::decibelsToGain (levelDb) / rms (n, 0, length));
        for (auto& s : n) s *= gain;
        return n;
    }

    /** Synthetische Stimme: Grundton mit Vibrato, Obertöne, Silben mit Pausen dazwischen. */
    std::vector<float> makeVoice (double sr, size_t length, double levelDb, std::vector<bool>& voiced, double period = 0.7)
    {
        std::vector<float> v (length, 0.0f);
        voiced.assign (length, false);
        double phase = 0.0;

        for (size_t i = 0; i < length; ++i)
        {
            const double t = (double) i / sr;
            const double cycle = std::fmod (t, period);              // 0,4 s Silbe, Rest Pause (0,4 = ohne Pause)
            if (cycle >= 0.4)
                continue;

            const double env = std::sin (MathConstants<double>::pi * cycle / 0.4);
            const double f0 = 140.0 + 25.0 * std::sin (MathConstants<double>::twoPi * 0.5 * t)
                                    + 3.0 * std::sin (MathConstants<double>::twoPi * 5.5 * t);
            phase += MathConstants<double>::twoPi * f0 / sr;

            double s = 0.0;
            for (int h = 1; h <= 30; ++h)
            {
                const double f = h * f0;
                if (f > sr * 0.45) break;
                // grobe Formanten bei ~500 Hz und ~1500 Hz
                const double formant = 1.0 + 3.0 * std::exp (-std::pow ((f - 500.0) / 200.0, 2.0))
                                           + 2.0 * std::exp (-std::pow ((f - 1500.0) / 300.0, 2.0));
                s += formant / h * std::sin (h * phase);
            }

            v[i] = (float) (env * s);
            voiced[i] = env > 0.3;
        }

        double sum = 0.0; size_t count = 0;
        for (size_t i = 0; i < length; ++i) if (voiced[i]) { sum += (double) v[i] * v[i]; ++count; }
        const auto gain = (float) (Decibels::decibelsToGain (levelDb) / std::sqrt (sum / (double) jmax ((size_t) 1, count)));
        for (auto& s : v) s *= gain;
        return v;
    }

    bool check (bool ok, const char* what)
    {
        std::printf ("  [%s] %s\n", ok ? " OK " : "FAIL", what);
        return ok;
    }

    /** Gesamtleistung eines Profils in dB. */
    double profileDb (const SpectralDenoiser::Profile& p)
    {
        double sum = 0.0;
        for (auto m : p.magnitudes) sum += (double) m * m;
        return 10.0 * std::log10 (jmax (sum, 1.0e-30));
    }
}

int main()
{
    bool allOk = true;

    for (const double sr : { 44100.0, 48000.0 })
    {
        for (const int order : { 8, 9, 10 })
        {
            std::printf ("\n=== %.0f Hz, FFT %d (%s) ===\n", sr, 1 << order,
                         order == 8 ? "Live" : order == 9 ? "Niedrige Latenz" : "Hohe Qualitaet");

            // ---------- 1. Null-Test ----------
            SpectralDenoiser d;
            d.prepare (sr, order);
            const int latency = d.getLatencySamples();
            std::printf ("Latenz: %d Samples = %.2f ms\n", latency, latency * 1000.0 / sr);

            Random rng (7);
            std::vector<float> x ((size_t) (sr * 2));
            for (auto& s : x) s = (rng.nextFloat() * 2.0f - 1.0f) * 0.5f;

            auto y = x;
            processInBlocks (d, y, {});

            // tatsächliche Verzögerung per Kreuzkorrelation suchen (unabhängig von der gemeldeten Latenz)
            int bestLag = 0;
            double bestCorr = -1.0;
            for (int lag = 0; lag <= 2 * d.getFftSize(); ++lag)
            {
                double c = 0.0;
                for (size_t i = (size_t) (2 * d.getFftSize()); i < (size_t) (sr * 0.5); ++i)
                    c += (double) x[i] * y[i + (size_t) lag];
                if (c > bestCorr) { bestCorr = c; bestLag = lag; }
            }

            float maxErr = 0.0f;
            for (size_t i = (size_t) d.getFftSize(); i + (size_t) bestLag < x.size(); ++i)
                maxErr = jmax (maxErr, std::abs (y[i + (size_t) bestLag] - x[i]));

            std::printf ("Gemessene Verzoegerung: %d Samples, max. Abweichung: %.2e\n", bestLag, (double) maxErr);
            allOk &= check (bestLag == latency, "gemeldete Latenz = tatsaechliche Verzoegerung");
            allOk &= check (maxErr < 1.0e-4f, "ohne Profil: Ausgabe = Eingabe (verlustfreie Rekonstruktion)");

            // ---------- 2. Rauschminderung ----------
            const size_t noiseOnly = (size_t) (sr * 3.0), withVoice = (size_t) (sr * 6.0), total = noiseOnly + withVoice;
            const auto noise = makeMicNoise (sr, total, -60.0);
            std::vector<bool> voicedPart;
            const auto voicePart = makeVoice (sr, withVoice, -20.0, voicedPart);

            std::vector<float> clean (total, 0.0f), input (total);
            std::vector<bool> isVoiced (total, false);
            for (size_t i = 0; i < withVoice; ++i) { clean[noiseOnly + i] = voicePart[i]; isVoiced[noiseOnly + i] = voicedPart[i]; }
            for (size_t i = 0; i < total; ++i) input[i] = clean[i] + noise[i];

            SpectralDenoiser dn;
            dn.prepare (sr, order);
            dn.startLearning (2.0);

            auto output = input;
            processInBlocks (dn, output, {});
            const auto lat = (size_t) dn.getLatencySamples();

            allOk &= check (dn.hasProfile() && ! dn.isLearning(), "Profil nach 2 s gelernt");

            // Rest-Rauschen im reinen Rausch-Teil nach dem Lernen (2,5 s .. 3,0 s)
            const auto a = (size_t) (sr * 2.5), len = (size_t) (sr * 0.5);
            std::vector<float> outAligned (total, 0.0f);
            for (size_t i = 0; i + lat < total; ++i) outAligned[i] = output[i + lat];

            const double noiseIn = rms (input, a, len), noiseOut = rms (outAligned, a, len);
            const double reduction = toDb (noiseIn) - toDb (noiseOut);
            std::printf ("Grundrauschen: %.1f dBFS -> %.1f dBFS  (Minderung %.1f dB, Grenze 18 dB)\n",
                         toDb (noiseIn), toDb (noiseOut), reduction);
            allOk &= check (reduction > 12.0, "Grundrauschen um mehr als 12 dB gesenkt");

            // Stimme: Fehler gegenüber der sauberen Stimme, nur in gesprochenen Stellen
            double sigE = 0.0, errIn = 0.0, errOut = 0.0, pauseIn = 0.0, pauseOut = 0.0;
            size_t pauses = 0;
            for (size_t i = noiseOnly; i + lat < total; ++i)
            {
                if (isVoiced[i])
                {
                    sigE   += (double) clean[i] * clean[i];
                    errIn  += (double) (input[i] - clean[i]) * (input[i] - clean[i]);
                    errOut += (double) (outAligned[i] - clean[i]) * (outAligned[i] - clean[i]);
                }
                else if (std::abs (clean[i]) < 1.0e-9f)
                {
                    pauseIn  += (double) input[i] * input[i];
                    pauseOut += (double) outAligned[i] * outAligned[i];
                    ++pauses;
                }
            }

            const double snrIn = 10.0 * std::log10 (sigE / errIn), snrOut = 10.0 * std::log10 (sigE / errOut);
            const double pauseReduction = 10.0 * std::log10 (pauseIn / jmax (pauseOut, 1.0e-30));
            std::printf ("Stimme: Signal/Stoerung %.1f dB -> %.1f dB (%+.1f dB)\n", snrIn, snrOut, snrOut - snrIn);
            std::printf ("Rauschen in Sprechpausen: -%.1f dB\n", pauseReduction);
            allOk &= check (snrOut > snrIn + 3.0, "Stimme insgesamt sauberer als vorher");
            allOk &= check (snrOut > 30.0, "Stimme kaum verfaerbt (Abstand > 30 dB)");
            allOk &= check (pauseReduction > 10.0, "Sprechpausen deutlich leiser");

            bool finite = true;
            for (auto s : output) finite = finite && std::isfinite (s);
            allOk &= check (finite, "keine NaN/Inf im Ausgang");

            // ---------- 3. Profil auf andere Samplerate übertragen ----------
            const auto profile = dn.getProfile();
            SpectralDenoiser other;
            other.prepare (sr == 44100.0 ? 48000.0 : 44100.0, order);
            other.setProfile (profile);
            auto again = input;
            processInBlocks (other, again, {});
            allOk &= check (profile.isValid() && other.hasProfile(), "Profil gespeichert und auf andere Samplerate uebertragen");
        }
    }

    // ---------- 4. Automatisch nachlernen ----------
    for (const int order : { 8, 9 })
    {
        const double sr = 48000.0;
        std::printf ("\n=== Automatisch nachlernen, %.0f Hz, FFT %d ===\n", sr, 1 << order);
        SpectralDenoiser::Settings relearn;
        relearn.autoRelearn = true;
        const size_t learnLen = (size_t) (sr * 2.5), restLen = (size_t) (sr * 10.0);

        // Profil aus 2 s Rauschen lernen; danach geht es mit "Automatisch nachlernen" weiter
        const auto learn = [&] (SpectralDenoiser& d, const std::vector<float>& x)
        {
            d.prepare (sr, order);
            d.startLearning (2.0);
            std::vector<float> head (x.begin(), x.begin() + (long) learnLen);
            processInBlocks (d, head, {});
            return d.getProfile();
        };

        // a) Rauschen wird 6 dB lauter -> Profil zieht nach
        {
            const auto x = makeMicNoise (sr, learnLen + restLen, -60.0);
            SpectralDenoiser d;
            const auto before = learn (d, x);
            std::vector<float> rest (x.begin() + (long) learnLen, x.end());
            for (auto& s : rest) s *= 2.0f;   // +6,02 dB
            processInBlocks (d, rest, relearn);
            const double change = profileDb (d.getProfile()) - profileDb (before);
            std::printf ("Rauschen +6,0 dB -> Profil %+.2f dB nach 10 s\n", change);
            allOk &= check (std::abs (change - 6.02) < 1.0, "Rauschen 6 dB lauter: Profil passt sich an (auf 1 dB)");
        }

        // b) Gesang ohne Pausen -> Profil bleibt exakt
        {
            const auto x = makeMicNoise (sr, learnLen + restLen, -60.0);
            std::vector<bool> voiced;
            const auto voice = makeVoice (sr, restLen, -20.0, voiced, 0.4);
            SpectralDenoiser d;
            const auto before = learn (d, x);
            std::vector<float> rest (x.begin() + (long) learnLen, x.end());
            for (size_t i = 0; i < restLen; ++i) rest[i] += voice[i];
            processInBlocks (d, rest, relearn);
            allOk &= check (d.getProfile().magnitudes == before.magnitudes, "Gesang ohne Pausen: Profil bleibt unveraendert");
        }

        // c) Sprache mit 0,8 s Pausen, Rauschen gleich -> nur Rauschen nachgelernt, keine Stimme in den Bändern
        {
            const auto x = makeMicNoise (sr, learnLen + restLen, -60.0);
            std::vector<bool> voiced;
            const auto voice = makeVoice (sr, restLen, -20.0, voiced, 1.2);
            SpectralDenoiser d;
            const auto before = learn (d, x);
            std::vector<float> rest (x.begin() + (long) learnLen, x.end());
            for (size_t i = 0; i < restLen; ++i) rest[i] += voice[i];
            processInBlocks (d, rest, relearn);
            const auto after = d.getProfile();
            double worst = -100.0;
            for (size_t k = 1; k < after.magnitudes.size(); ++k)
            {
                const double f = (double) k * sr / after.fftSize;
                if (f > 80.0 && f < 8000.0)
                    worst = jmax (worst, 20.0 * std::log10 (jmax ((double) after.magnitudes[k], 1.0e-12)
                                                          / jmax ((double) before.magnitudes[k], 1.0e-12)));
            }
            const double total = profileDb (after) - profileDb (before);
            std::printf ("Sprache mit Pausen: Profil %+.2f dB gesamt, lautestes Band %+.2f dB\n", total, worst);
            allOk &= check (std::abs (total) < 1.0 && worst < 3.0, "Sprache mit Pausen: nur Rauschen nachgelernt, keine Stimme im Profil");
        }
    }

    std::printf ("\n%s\n", allOk ? "ALLE PRUEFUNGEN BESTANDEN" : "MINDESTENS EINE PRUEFUNG FEHLGESCHLAGEN");
    return allOk ? 0 : 1;
}
