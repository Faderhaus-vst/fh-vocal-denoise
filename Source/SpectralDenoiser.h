#pragma once

#include <juce_dsp/juce_dsp.h>

/**
    Rauschentfernung per spektraler Subtraktion (ein Kanal).

    Ablauf: Das Signal wird in kurze, überlappende Stücke zerlegt (STFT, 75 % Überlappung,
    sqrt-Hann-Fenster). Für jedes Frequenzband wird die gelernte Rauschleistung von der
    aktuellen Leistung abgezogen. Damit es natürlich klingt:
      - "Max. Reduktion" begrenzt, wie stark ein Band höchstens gedämpft wird,
      - die Dämpfung wird über Nachbarbänder und über die Zeit geglättet
        (verhindert das typische "Blubbern" / Musical Noise).

    Ohne gelerntes Profil ist die Ausgabe exakt das Eingangssignal, verzögert um
    getLatencySamples() (fftSize - hopSize).

    Threading: prepare()/startLearning()/setProfile()/getProfile() vom Message-Thread,
    process() vom Audio-Thread. Der Audio-Thread wartet nie auf einen Lock und alloziert nicht.
*/
class SpectralDenoiser
{
public:
    struct Settings
    {
        float strength = 1.5f;          // Faktor auf das gelernte Rauschen (1 = genau das Profil)
        float maxReductionDb = 18.0f;   // höchstens so viel dämpfen
        float smoothing = 0.5f;         // 0 = schnell, 1 = sehr ruhig
        bool listenToRemoved = false;   // nur das Entfernte ausgeben (zum Einstellen)
        bool autoRelearn = false;       // Profil in Sprechpausen langsam nachführen
    };

    struct Profile
    {
        std::vector<float> magnitudes;  // RMS-Amplitude des Rauschens pro Frequenzband, sqrt(mittlere Leistung) (fftSize/2 + 1)
        int fftSize = 0;
        double sampleRate = 0.0;

        bool isValid() const noexcept   { return fftSize > 0 && sampleRate > 0.0 && (int) magnitudes.size() == fftSize / 2 + 1; }

        /** Rechnet das Profil auf eine andere FFT-Größe / Samplerate um (über die Frequenz der Bänder). */
        Profile remappedTo (int newFftSize, double newSampleRate) const;
    };

    /** Automatisch nachlernen: Ein Fenster gilt als "nur Rauschen", wenn seine Leistung höchstens 10 dB vom
        Profil abweicht und kein Band mehr als 10 dB über dem so skalierten Profil liegt (Gesang hat Obertöne
        weit darüber). Erst nach relearnQuietSeconds solcher Fenster am Stück wird nachgeführt, mit der
        Zeitkonstante relearnSeconds; die letzten relearnGuardSeconds vor einem Wortanfang werden verworfen. */
    static constexpr double relearnQuietSeconds = 0.5, relearnSeconds = 1.5, relearnGuardSeconds = 0.05;

    /** Allokiert alles Nötige. Nicht auf dem Audio-Thread aufrufen. fftOrder 9 = 512 Punkte. */
    void prepare (double sampleRate, int fftOrder);
    void reset();

    int getFftSize() const noexcept          { return fftSize; }
    int getHopSize() const noexcept          { return hopSize; }
    /** Ein Sample ist erst fertig, wenn das letzte Fenster, das es enthält, verarbeitet wurde:
        Verzögerung = volle Fenstergröße. (Vom Messprogramm per Kreuzkorrelation geprüft.) */
    int getLatencySamples() const noexcept   { return fftSize; }
    double getSampleRate() const noexcept    { return sampleRate; }

    /** Verarbeitet die Samples an Ort und Stelle (Audio-Thread). */
    void process (float* samples, int numSamples, const Settings&) noexcept;

    // --- Lernen ---
    void startLearning (double seconds);
    void cancelLearning();
    bool isLearning() const noexcept         { return learningRequested.load() || learning.load(); }
    float getLearningProgress() const noexcept;

    // --- Profil ---
    bool hasProfile() const noexcept         { return profileActive.load(); }
    Profile getProfile() const;
    void setProfile (const Profile&);
    void clearProfile();

    // --- Anzeige: letzte Spektren (Amplitude pro Band) ---
    void copySpectra (std::vector<float>& input, std::vector<float>& output, std::vector<float>& noise) const;

private:
    void processFrame (const Settings&) noexcept;
    void takePendingProfile() noexcept;
    void relearnInPauses() noexcept;

    double sampleRate = 44100.0;
    int fftOrder = 9, fftSize = 512, hopSize = 128, numBins = 257, rover = 0;
    float olaScale = 0.5f;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, inFifo, outFifo, outAccum, fftData, magnitudes, smoothedPower, gains, smoothedGains, tempGains;

    // Profil, das der Audio-Thread benutzt
    std::vector<float> activeProfile;
    std::atomic<bool> profileActive { false };

    // Übergabe Message-Thread -> Audio-Thread
    mutable juce::SpinLock pendingLock;
    std::vector<float> pendingProfile;
    bool pendingIsClear = false;
    std::atomic<bool> pendingAvailable { false };

    // Übergabe Audio-Thread -> Message-Thread (gelerntes Profil)
    mutable juce::SpinLock publishedLock;
    std::vector<float> publishedProfile;
    std::atomic<bool> publishPending { false };

    // Lernen
    std::vector<float> learnAccumulator;
    std::atomic<bool> learningRequested { false }, learning { false };
    std::atomic<int> learnedFrames { 0 }, learnTargetFrames { 1 };

    // Automatisch nachlernen (nur Audio-Thread): Rauschleistung der letzten Fenster, erst nach einer
    // halben Sekunde Pause und mit Verzögerung übernommen, damit kein Wortanfang ins Profil gerät
    std::vector<float> relearnPower, relearnDelay;   // Profil als Leistung; Ringpuffer delayFrames x numBins
    bool relearnSynced = false;
    int quietFrames = 0, delayFrames = 1, delayCount = 0, delayHead = 0, publishCountdown = 0;

    // Anzeige
    mutable juce::SpinLock vizLock;
    std::vector<float> vizInput, vizOutput, vizNoise;
};
