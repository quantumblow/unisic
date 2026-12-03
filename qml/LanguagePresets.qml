pragma Singleton
import QtQuick

// Single source of truth for the translation target presets. Both the
// transcript window and the OCR result window build their chips/combo from
// this list, so the two cannot drift again.
//
// The values are the names written into the translation prompt, not display
// strings: they stay in English in every UI language, and the free-text field
// on both windows still accepts any other name by hand. Every entry has an
// alias in BilingualSubtitles.cpp's tag table, so a translation lands on the
// expected file tag (en, zh, zh_TW, ja, ...).
//
// This list describes the configured OpenAI-compatible / Ollama endpoint, which
// is what both windows talk to today. A future built-in local engine may cover
// fewer languages: when it lands, the active engine's own list must win and
// this table becomes the fallback for the remote path, not the whole story.
QtObject {
    readonly property var translationTargets: [
        "English", "Simplified Chinese", "Traditional Chinese", "Japanese",
        "Korean", "Polish", "German", "French", "Spanish", "Italian",
        "Russian", "Portuguese", "Ukrainian", "Turkish", "Vietnamese", "Thai",
        "Indonesian", "Arabic", "Hindi"
    ]
}
