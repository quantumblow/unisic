#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>

#include "LocalTranslator.h"

class Settings;
class Translator;
template <typename T>
class QFutureWatcher;

// The one seam every translation path goes through. It owns the remote
// OpenAI-compatible client and the built-in CTranslate2 backend and decides
// which one a request uses:
//
//   Auto   - the built-in engine when its Chinese<->English pack for this text
//            is installed, otherwise the remote service when one is configured.
//   Local  - the built-in engine only; a missing model or an unsupported pair
//            is an error that names the cause.
//   Remote - the configured endpoint only, unchanged from before.
//
// A Request is shaped the way the caller has the text (numbered OCR lines, one
// whole-text block, or an exact selected fragment), not the way either backend
// wants it. The seam builds the prompt for the remote path and the
// SentencePiece input for the local path.
class TranslationEngine : public QObject
{
    Q_OBJECT

public:
    enum class Backend { None, Local, Remote };
    enum class Preference { Auto, Local, Remote };

    struct Request {
        enum Kind { Numbered, WholeText, Partial };
        Kind kind = WholeText;
        QString target;
        QStringList lines; // Numbered
        QString text;      // WholeText source or Partial selection
        QString context;   // Partial line context, remote only
        // Replaces the default remote system prompt. The transcript window
        // carries its own numbered wording (the detected source language);
        // the local backend ignores it.
        QString systemPrompt;
    };

    // One piece of the answer as it streams in. The local engine answers in one
    // piece (the whole chunk is decoded on the worker thread).
    using Delta = std::function<void(const QString &partial)>;
    // `lines` is one entry per requested line when the engine answered line by
    // line (the local path); it is empty when `answer` still has to be parsed
    // (the remote path, whose numbered text the caller already understands).
    using Done = std::function<void(const QString &answer, const QStringList &lines,
                                    const QString &error, bool retryable)>;
    using Progress = std::function<void(int done, int total)>;

    explicit TranslationEngine(Settings *settings = nullptr, QObject *parent = nullptr);
    ~TranslationEngine() override;
    TranslationEngine(const TranslationEngine &) = delete;
    TranslationEngine &operator=(const TranslationEngine &) = delete;

    Preference preference() const;
    // The backend a request with this text and target would really use.
    Backend backendFor(const QString &text, const QString &target) const;
    // True when this text has a local pack installed for the target.
    bool localReadyFor(const QString &text, const QString &target) const;
    // The reason a request for this text and target cannot run, ready to show
    // to the user. Empty while the request can run.
    QString setupError(const QString &text, const QString &target) const;
    bool remoteReady() const;
    // The Translate button is enabled only when some engine could answer. The
    // exact text is not known yet, so Auto means "a local pack OR a remote
    // endpoint"; the per-request decision is backendFor().
    bool configured() const;

    // `done` fires exactly once unless a later request or cancel() moved the
    // generation first, in which case the late answer is dropped silently.
    void translate(const Request &request, Delta delta, Done done, Progress progress = {});
    void cancel();
    bool busy() const { return m_localBusy || m_remoteBusy; }

signals:
    void stateChanged();

private:
    struct Job {
        quint64 seq = 0;
        Request request;
        Done done;
        Delta delta;
        Progress progress;
    };

    void startRemote(const Job &job);
    void startLocal(const Job &job, const QString &pack, const QString &modelDir);
    void localFinished(QFutureWatcher<Translate::LocalTranslator::Output> *watcher);
    void beginNext();
    QString unavailableError(const Request &request) const;
    QString sampleText(const Request &request) const;

    Settings *m_settings = nullptr;
    Translator *m_remote = nullptr;
    std::shared_ptr<Translate::LocalTranslator> m_local;

    quint64 m_seq = 0;
    Job m_job;         // the local job on the worker thread
    Job m_next;        // a request that arrived while that job was still running
    bool m_hasNext = false;
    bool m_localBusy = false;
    bool m_remoteBusy = false;
    std::shared_ptr<std::atomic_bool> m_abort;
};
