// Ícones de traço 24x24 (Lucide, ISC), os mesmos dos outros apps da família (icons.js).
#include "ui/Icons.h"

#include <map>

namespace bb::icons
{
namespace
{
    struct Entry { const char* name; const char* body; };

    const Entry entries[] = {
        { "gear", R"svg(<circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06A1.65 1.65 0 0 0 4.68 15a1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06A1.65 1.65 0 0 0 9 4.68a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06A1.65 1.65 0 0 0 19.4 9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 0 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/>)svg" },
        { "plug", R"svg(<path d="M12 22v-5"/><path d="M9 8V2"/><path d="M15 8V2"/><path d="M18 8v5a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4V8Z"/>)svg" },
        { "layers", R"svg(<polygon points="12 2 2 7 12 12 22 7 12 2"/><polyline points="2 17 12 22 22 17"/><polyline points="2 12 12 17 22 12"/>)svg" },
        { "save", R"svg(<path d="M19 21H5a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h11l5 5v11a2 2 0 0 1-2 2z"/><polyline points="17 21 17 13 7 13 7 21"/><polyline points="7 3 7 8 15 8"/>)svg" },
        { "zap", R"svg(<path d="M13 2 3 14h9l-1 8 10-12h-9z"/>)svg" },
        { "info", R"svg(<circle cx="12" cy="12" r="10"/><path d="M12 16v-4"/><path d="M12 8h.01"/>)svg" },
        { "record", R"svg(<circle cx="12" cy="12" r="7" fill="currentColor" stroke="none"/>)svg" },
        { "play", R"svg(<polygon points="6 3 20 12 6 21 6 3"/>)svg" },
        { "skip-back", R"svg(<polygon points="19 20 9 12 19 4 19 20"/><line x1="5" y1="19" x2="5" y2="5"/>)svg" },
        { "stop", R"svg(<rect x="5" y="5" width="14" height="14" rx="2"/>)svg" },
        { "pause", R"svg(<rect x="14" y="4" width="4" height="16" rx="1"/><rect x="6" y="4" width="4" height="16" rx="1"/>)svg" },
        { "chevron-down", R"svg(<path d="m6 9 6 6 6-6"/>)svg" },
        { "chevron-left", R"svg(<path d="m15 18-6-6 6-6"/>)svg" },
        { "speaker", R"svg(<rect x="4" y="2" width="16" height="20" rx="2"/><circle cx="12" cy="14" r="4"/><line x1="12" y1="6" x2="12.01" y2="6"/>)svg" },
        { "piano", R"svg(<rect x="2" y="4" width="20" height="16" rx="2"/><path d="M7 4v9h2V4"/><path d="M15 4v9h2V4"/><path d="M12 13v7"/><path d="M8 13v7"/><path d="M16 13v7"/>)svg" },
        { "repeat", R"svg(<path d="m17 2 4 4-4 4"/><path d="M3 11v-1a4 4 0 0 1 4-4h14"/><path d="m7 22-4-4 4-4"/><path d="M21 13v1a4 4 0 0 1-4 4H3"/>)svg" },
        { "plus", R"svg(<path d="M5 12h14"/><path d="M12 5v14"/>)svg" },
        { "upload", R"svg(<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="17 8 12 3 7 8"/><line x1="12" y1="3" x2="12" y2="15"/>)svg" },
        { "more", R"svg(<circle cx="12" cy="12" r="1"/><circle cx="19" cy="12" r="1"/><circle cx="5" cy="12" r="1"/>)svg" },
        { "target", R"svg(<circle cx="12" cy="12" r="10"/><circle cx="12" cy="12" r="6"/><circle cx="12" cy="12" r="2"/>)svg" },
        { "drum", R"svg(<path d="m2 2 8 8"/><path d="m22 2-8 8"/><ellipse cx="12" cy="9" rx="10" ry="5"/><path d="M7 13.4v7.9"/><path d="M12 14v8"/><path d="M17 13.4v7.9"/><path d="M2 9v8a10 5 0 0 0 20 0V9"/>)svg" },
        { "metronome", R"svg(<path d="M12 11.4V9.1"/><path d="m12 17 6.59-6.59"/><path d="m15.05 5.7-.218-.691a3 3 0 0 0-5.663 0L4.418 19.695A1 1 0 0 0 5.37 21h13.253a1 1 0 0 0 .951-1.31L18.45 16.2"/><circle cx="20" cy="9" r="2"/>)svg" },
        { "waves", R"svg(<path d="M2 6c.6.5 1.2 1 2.5 1C7 7 7 5 9.5 5c2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1"/><path d="M2 12c.6.5 1.2 1 2.5 1 2.5 0 2.5-2 5-2 2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1"/><path d="M2 18c.6.5 1.2 1 2.5 1 2.5 0 2.5-2 5-2 2.6 0 2.4 2 5 2 2.5 0 2.5-2 5-2 1.3 0 1.9.5 2.5 1"/>)svg" },
        { "sliders", R"svg(<line x1="4" y1="21" x2="4" y2="14"/><line x1="4" y1="10" x2="4" y2="3"/><line x1="12" y1="21" x2="12" y2="12"/><line x1="12" y1="8" x2="12" y2="3"/><line x1="20" y1="21" x2="20" y2="16"/><line x1="20" y1="12" x2="20" y2="3"/><line x1="1" y1="14" x2="7" y2="14"/><line x1="9" y1="8" x2="15" y2="8"/><line x1="17" y1="16" x2="23" y2="16"/>)svg" },
        { "folder", R"svg(<path d="M22 19a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h5l2 3h9a2 2 0 0 1 2 2z"/>)svg" },
        { "download", R"svg(<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="7 10 12 15 17 10"/><line x1="12" y1="15" x2="12" y2="3"/>)svg" },
        { "volume", R"svg(<polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"/><path d="M15.54 8.46a5 5 0 0 1 0 7.07"/><path d="M19.07 4.93a10 10 0 0 1 0 14.14"/>)svg" },
        { "scissors", R"svg(<circle cx="6" cy="6" r="3"/><path d="M8.12 8.12 12 12"/><path d="M20 4 8.12 15.88"/><circle cx="6" cy="18" r="3"/><path d="M14.8 14.8 20 20"/>)svg" },
        { "undo", R"svg(<path d="M9 14 4 9l5-5"/><path d="M4 9h10.5a5.5 5.5 0 0 1 5.5 5.5a5.5 5.5 0 0 1-5.5 5.5H11"/>)svg" },
        { "trash", R"svg(<path d="M3 6h18"/><path d="M19 6v14c0 1-1 2-2 2H7c-1 0-2-1-2-2V6"/><path d="M8 6V4c0-1 1-2 2-2h4c1 0 2 1 2 2v2"/><line x1="10" x2="10" y1="11" y2="17"/><line x1="14" x2="14" y1="11" y2="17"/>)svg" },
        { "x", R"svg(<path d="M18 6 6 18"/><path d="m6 6 12 12"/>)svg" },
        { "arrow-right", R"svg(<path d="M5 12h14"/><path d="m12 5 7 7-7 7"/>)svg" },
        { "eraser", R"svg(<path d="m7 21-4.3-4.3c-1-1-1-2.5 0-3.4l9.6-9.6c1-1 2.5-1 3.4 0l5.6 5.6c1 1 1 2.5 0 3.4L13 21"/><path d="M22 21H7"/><path d="m5 11 9 9"/>)svg" },
        { "volume-x", R"svg(<polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"/><line x1="22" x2="16" y1="9" y2="15"/><line x1="16" x2="22" y1="9" y2="15"/>)svg" },
        { "check", R"svg(<path d="M20 6 9 17l-5-5"/>)svg" },
        { "search", R"svg(<circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/>)svg" },
        { "star", R"svg(<polygon points="12 2 15.09 8.26 22 9.27 17 14.14 18.18 21.02 12 17.77 5.82 21.02 7 14.14 2 9.27 8.91 8.26 12 2"/>)svg" },
        { "music", R"svg(<path d="M9 18V5l12-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="18" cy="16" r="3"/>)svg" },
        { "file", R"svg(<path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z"/><path d="M14 2v4a2 2 0 0 0 2 2h4"/>)svg" },
        { "headphones", R"svg(<path d="M3 14h3a2 2 0 0 1 2 2v3a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-7a9 9 0 0 1 18 0v7a2 2 0 0 1-2 2h-1a2 2 0 0 1-2-2v-3a2 2 0 0 1 2-2h3"/>)svg" },
        { "power", R"svg(<path d="M12 2v10"/><path d="M18.4 6.6a9 9 0 1 1-12.77.04"/>)svg" },
        { "arrow-up", R"svg(<path d="m5 12 7-7 7 7"/><path d="M12 19V5"/>)svg" },
        { "arrow-down", R"svg(<path d="M12 5v14"/><path d="m19 12-7 7-7-7"/>)svg" },
    };

    const char* bodyOf (const juce::String& name)
    {
        for (const auto& e : entries)
            if (name == e.name)
                return e.body;
        return nullptr;
    }
}

const juce::Drawable* get (const juce::String& name, juce::Colour colour)
{
    // Cache por nome + cor (paint chama muitas vezes; criar do SVG a cada vez seria lento).
    static std::map<juce::String, std::unique_ptr<juce::Drawable>> cache;
    const auto key = name + "#" + colour.toString();
    if (auto it = cache.find (key); it != cache.end())
        return it->second.get();

    const auto* body = bodyOf (name);
    if (body == nullptr)
        return nullptr;

    const auto hex = "#" + colour.toDisplayString (false);
    const auto svg = juce::String ("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"")
                   + hex + "\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
                   + juce::String (body).replace ("currentColor", hex) + "</svg>";

    std::unique_ptr<juce::Drawable> d;
    if (auto xml = juce::parseXML (svg))
        d = juce::Drawable::createFromSVG (*xml);
    return (cache[key] = std::move (d)).get();
}

void draw (juce::Graphics& g, const juce::String& name, juce::Rectangle<float> area, juce::Colour colour)
{
    // Escala pelo viewBox 24x24 (não pelo contorno do desenho), num quadrado centrado na área.
    if (auto* d = get (name, colour.withAlpha (1.0f)))
    {
        const auto side = juce::jmin (area.getWidth(), area.getHeight());
        const auto sq = area.withSizeKeepingCentre (side, side);
        d->draw (g, colour.getFloatAlpha(),
                 juce::AffineTransform::scale (side / 24.0f).translated (sq.getX(), sq.getY()));
    }
}

} // namespace bb::icons
