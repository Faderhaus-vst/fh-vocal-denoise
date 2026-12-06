#include "PluginProcessor.h"

// Werks-Presets (Aufbau wie FH Kit / FH Microwave): Kategorie nach Einsatz, je Kategorie von zurückhaltend
// über die Arbeitseinstellung bis extrem. Nur Abweichungen vom Standard (Stärke 1.5x, Max. Reduktion 18 dB,
// Glättung 50 %, Qualität 0 = Niedrige Latenz / 1 = Hohe Qualität / 2 = Live,
// Nur Entferntes hören aus, Automatisch nachlernen aus), Werte in Anzeige-Einheiten.
// Presets stellen nur den Charakter ein; das gelernte Rauschprofil bleibt beim Wechsel erhalten.
std::vector<pb::Preset> VocalDenoiseProcessor::getFactoryPresets()
{
    return {
        { "Gesang", "Hauch von Rauschen",         { { "strength", 1.0f }, { "reduction", 8 },  { "smoothing", 60 } } },
        { "Gesang", "Gesang sauber",              { { "reduction", 15 },                        { "quality", 1 } } },
        { "Gesang", "Gesang kräftig",        { { "strength", 2.2f }, { "reduction", 26 }, { "smoothing", 60 }, { "quality", 1 } } },

        { "Sprache", "Podcast",         { { "strength", 1.6f }, { "reduction", 20 }, { "smoothing", 70 } } },
        { "Sprache", "Interview draußen", { { "strength", 2.5f }, { "reduction", 30 }, { "smoothing", 80 }, { "autolearn", 1 } } },

        { "Aufnahme", "Lüfter und Brummen",  { { "strength", 2.0f }, { "reduction", 24 }, { "smoothing", 40 }, { "quality", 1 } } },
        { "Aufnahme", "Stark verrauscht",         { { "strength", 3.0f }, { "reduction", 40 }, { "smoothing", 85 }, { "quality", 1 } } },

        { "Live", "Live mit wenig Latenz",        { { "strength", 1.4f }, { "reduction", 12 }, { "smoothing", 40 }, { "quality", 2 } } },
    };
}
