// FH Vocal Denoise: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: FH Kit\I18N.md.
// Preset-Namen und -Kategorien: Schlüssel = bisheriger deutscher Name (steht so in Projekten), nie ändern.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter (Host und Regler-Beschriftung)
        { "param.strength",   "Strength",          "Stärke" },
        { "param.reduction",  "Max. Reduction",    "Max. Reduktion" },
        { "param.smoothing",  "Smoothing",         "Glättung" },
        { "param.quality",    "Quality",           "Qualität" },
        { "param.listen",     "Listen to Removed", "Nur Entferntes hören" },
        { "param.autolearn",  "Auto Re-Learn",     "Automatisch nachlernen" },
        { "choice.quality.lowLatency",  "Low Latency",   "Niedrige Latenz" },
        { "choice.quality.highQuality", "High Quality",  "Hohe Qualität" },
        { "choice.quality.live",        "Live",          "Live" },

        // Oberfläche
        { "label.clearProfile",  "Clear Profile",                       "Profil löschen" },
        { "label.learn",         "Learn Noise (stay silent for 2 s)",   "Rauschen lernen (2 s still sein)" },
        { "label.relearn",       "Re-Learn Noise (stay silent for 2 s)", "Rauschen neu lernen (2 s still sein)" },
        { "label.learning",      "Learning noise... {0} %   (Cancel)",  "Lerne Rauschen... {0} %   (Abbrechen)" },
        { "status.learning",     "Don't speak now - recording the noise floor only.",
                                 "Jetzt nicht sprechen - nur das Grundrauschen aufnehmen." },
        { "status.active",       "Profile active - noise floor is being removed.",
                                 "Profil aktiv - Grundrauschen wird entfernt." },
        { "status.noProfile",    "No profile yet: mic on, stay silent, then click \"Learn Noise\".",
                                 "Noch kein Profil: Mikro an, still sein, dann \"Rauschen lernen\" klicken." },
        { "label.output",        "Output",          "Ausgang" },
        { "label.input",         "Input",           "Eingang" },
        { "label.noiseProfile",  "Noise Profile",   "Rauschprofil" },

        // Tooltips
        { "tip.strength",  "How much of the learned noise is subtracted. More = cleaner, but duller.",
                           "Wie viel vom gelernten Rauschen abgezogen wird. Mehr = sauberer, aber eher dumpf." },
        { "tip.reduction", "The most a frequency band gets turned down. Less = more natural.",
                           "Wie stark ein Frequenzband höchstens leiser wird. Weniger = natürlicher." },
        { "tip.smoothing", "Calms the processing and prevents \"bubbling\". More = smoother, but slower.",
                           "Beruhigt die Regelung und verhindert \"Blubbern\". Mehr = ruhiger, aber träger." },
        { "tip.listen",    "For checking: hear only what gets removed. If you hear voice in it, the strength is too high.",
                           "Zum Prüfen: hört nur, was entfernt wird. Klingt da Stimme mit, ist die Stärke zu hoch." },
        { "tip.autolearn", "Slowly updates the noise profile in speech pauses (0.5 s and longer) when the noise changes. Vocals never get into the profile.",
                           "Führt das Rauschprofil in Sprechpausen (ab 0,5 s) langsam nach, wenn sich das Rauschen ändert. Gesang kommt nie ins Profil." },
        { "tip.quality",   "Low Latency for live use, High Quality for mixing, Live for the lowest latency (about 6 ms).",
                           "Niedrige Latenz für live, Hohe Qualität zum Mischen, Live für die kleinste Latenz (etwa 6 ms)." },

        // Preset-Kategorien (Gesang, Sprache kommen aus dem Kit)
        { "Aufnahme",               "Recording",              "Aufnahme" },
        { "Live",                   "Live",                   "Live" },

        // Werks-Presets
        { "Hauch von Rauschen",     "Hint of Noise",          "Hauch von Rauschen" },
        { "Gesang sauber",          "Clean Vocals",           "Gesang sauber" },
        { "Gesang kräftig",         "Strong Vocals",          "Gesang kräftig" },
        { "Podcast",                "Podcast",                "Podcast" },
        { "Interview draußen",      "Outdoor Interview",      "Interview draußen" },
        { "Lüfter und Brummen",     "Fans and Hum",           "Lüfter und Brummen" },
        { "Stark verrauscht",       "Very Noisy",             "Stark verrauscht" },
        { "Live mit wenig Latenz",  "Live with Low Latency",  "Live mit wenig Latenz" },
    };
    return table;
}
