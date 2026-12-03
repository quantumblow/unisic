#include "TranslationEngine.h"

#include "Settings.h"
#include "TranslationModels.h"
#include "ocr/Translator.h"

#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>

namespace {

QString kindLines(const TranslationEngine::Request &request)
{
    // A numbered OCR chunk usually has no `text`: the lines are the request.
    return request.text.isEmpty() ? request.lines.join(QLatin1Char('\n')) : request.text;
}

} // namespace

TranslationEngine::TranslationEngine(Settings *settings, QObject *parent)
    : QObject(parent)
    , m_settings(settings)
    , m_remote(new Translator(settings, this))
    , m_local(std::make_shared<Translate::LocalTranslator>())
{
    if (m_settings)
        connect(m_settings, &Settings::translationEngineChanged, this,
                &TranslationEngine::stateChanged);
}

TranslationEngine::~TranslationEngine()
{
    if (m_abort)
        m_abort->store(true);
}

TranslationEngine::Preference TranslationEngine::preference() const
{
    const QString value = m_settings ? m_settings->translationEngine() : QString();
    if (value == QLatin1String("local"))
        return Preference::Local;
    if (value == QLatin1String("remote"))
        return Preference::Remote;
    return Preference::Auto;
}

QString TranslationEngine::sampleText(const Request &request) const
{
    return kindLines(request);
}

bool TranslationEngine::remoteReady() const
{
    return m_remote && m_remote->configured();
}

bool TranslationEngine::localReadyFor(const QString &text, const QString &target) const
{
    const QString pack = TranslationModels::packForText(text, target);
    return !pack.isEmpty() && TranslationModels::installed(pack);
}

QString TranslationEngine::setupError(const QString &text, const QString &target) const
{
    Request request;
    request.kind = Request::WholeText;
    request.text = text;
    request.target = target;
    return unavailableError(request);
}

TranslationEngine::Backend TranslationEngine::backendFor(const QString &text,
                                                        const QString &target) const
{
    const bool localReady = localReadyFor(text, target);
    switch (preference()) {
    case Preference::Local:
        return localReady ? Backend::Local : Backend::None;
    case Preference::Remote:
        return remoteReady() ? Backend::Remote : Backend::None;
    case Preference::Auto:
        break;
    }
    if (localReady)
        return Backend::Local;
    if (remoteReady())
        return Backend::Remote;
    return Backend::None;
}

bool TranslationEngine::configured() const
{
    switch (preference()) {
    case Preference::Local:
        return TranslationModels::anyInstalled();
    case Preference::Remote:
        return remoteReady();
    case Preference::Auto:
        break;
    }
    return TranslationModels::anyInstalled() || remoteReady();
}

QString TranslationEngine::unavailableError(const Request &request) const
{
    const QString sample = sampleText(request);
    const QString pack = TranslationModels::packForText(sample, request.target);
    const Preference pref = preference();
    if (pref == Preference::Remote)
        return tr("Set the translation endpoint and model in Settings > General");
    if (!pack.isEmpty() && !TranslationModels::installed(pack))
        return tr("The built-in translation model %1 is not installed. Open Settings > General "
                  "> Translation to add it.")
            .arg(TranslationModels::packName(pack));
    if (pack.isEmpty()) {
        if (pref == Preference::Local)
            return tr("The built-in engine translates only between Chinese and English.");
        return tr("The built-in engine translates only between Chinese and English. Set up a "
                  "remote service in Settings > General for other languages.");
    }
    return tr("Set up translation in Settings > General");
}

void TranslationEngine::translate(const Request &request, Delta delta, Done done,
                                  Progress progress)
{
    const quint64 seq = ++m_seq;
    Job job;
    job.seq = seq;
    job.request = request;
    job.done = std::move(done);
    job.delta = std::move(delta);
    job.progress = std::move(progress);

    const Backend backend = backendFor(sampleText(request), request.target);
    if (backend == Backend::None) {
        if (job.done)
            job.done(QString(), QStringList(), unavailableError(request), false);
        return;
    }
    if (backend == Backend::Remote) {
        startRemote(job);
        return;
    }
    if (m_localBusy) {
        // The only way here is Cancel followed immediately by Translate: the
        // old worker has not observed the abort yet. Keep the new request and
        // start it as soon as the old one returns.
        m_hasNext = true;
        m_next = job;
        return;
    }
    const QString pack = TranslationModels::packForText(sampleText(request), request.target);
    startLocal(job, pack, TranslationModels::packDir(pack));
}

void TranslationEngine::cancel()
{
    ++m_seq;
    m_hasNext = false;
    m_next = Job();
    if (m_abort)
        m_abort->store(true);
    if (m_remote)
        m_remote->cancel();
    m_remoteBusy = false;
}

void TranslationEngine::startRemote(const Job &job)
{
    m_remoteBusy = true;
    QString system;
    QString body;
    switch (job.request.kind) {
    case Request::Numbered:
        system = Translator::numberedPrompt(job.request.target);
        body = Translator::numberedRequest(job.request.lines);
        break;
    case Request::Partial:
        system = Translator::partialPrompt(job.request.target);
        body = Translator::partialRequest(job.request.context, job.request.text);
        break;
    case Request::WholeText:
        system = Translator::systemPrompt(job.request.target);
        body = job.request.text;
        break;
    }
    if (!job.request.systemPrompt.isEmpty())
        system = job.request.systemPrompt;
    m_remote->translateStreaming(
        system, body, job.delta,
        [this, job](const QString &answer, const QString &error, bool retryable) {
            if (job.seq != m_seq)
                return;
            m_remoteBusy = false;
            if (job.done)
                job.done(answer, QStringList(), error, retryable);
            beginNext();
        });
}

void TranslationEngine::startLocal(const Job &job, const QString &pack, const QString &modelDir)
{
    m_job = job;
    m_localBusy = true;
    m_abort = std::make_shared<std::atomic_bool>(false);
    QStringList lines;
    switch (job.request.kind) {
    case Request::Numbered:
        lines = job.request.lines;
        break;
    case Request::WholeText:
        lines = job.request.text.split(QLatin1Char('\n'));
        break;
    case Request::Partial:
        // Opus-MT has no notion of a surrounding line; the fragment is the
        // sentence it translates.
        lines = QStringList{job.request.text};
        break;
    }
    auto *watcher = new QFutureWatcher<Translate::LocalTranslator::Output>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher] { localFinished(watcher); });
    const std::shared_ptr<Translate::LocalTranslator> local = m_local;
    const std::shared_ptr<std::atomic_bool> abort = m_abort;
    watcher->setFuture(QtConcurrent::run(
        [local, lines, pack, modelDir, abort] {
            return local->translate(lines, pack, modelDir,
                                    [abort] { return abort->load(); });
        }));
}

void TranslationEngine::localFinished(QFutureWatcher<Translate::LocalTranslator::Output> *watcher)
{
    const Translate::LocalTranslator::Output output = watcher->result();
    watcher->deleteLater();
    m_localBusy = false;
    const Job job = m_job;
    m_job = Job();
    if (job.seq != m_seq) {
        beginNext();
        return;
    }
    if (output.cancelled) {
        beginNext();
        return;
    }
    if (!output.error.isEmpty()) {
        // Auto promised "local when it is there, remote when it is not". A
        // model that fails its own hash check is "not there".
        if (preference() == Preference::Auto && remoteReady()) {
            startRemote(job);
            return;
        }
        if (job.done)
            job.done(QString(), QStringList(),
                     tr("The built-in translation model could not be loaded: %1")
                         .arg(output.error),
                     false);
        beginNext();
        return;
    }
    QString answer;
    switch (job.request.kind) {
    case Request::Numbered: {
        QStringList numbered;
        numbered.reserve(output.lines.size());
        for (int i = 0; i < output.lines.size(); ++i)
            numbered.append(QStringLiteral("%1. %2").arg(i + 1).arg(output.lines.at(i)));
        answer = numbered.join(QLatin1Char('\n'));
        break;
    }
    case Request::WholeText:
        answer = output.lines.join(QLatin1Char('\n'));
        break;
    case Request::Partial:
        answer = output.lines.value(0);
        break;
    }
    if (job.progress)
        job.progress(output.lines.size(), output.lines.size());
    if (job.done)
        job.done(answer, output.lines, QString(), false);
    beginNext();
}

void TranslationEngine::beginNext()
{
    if (!m_hasNext)
        return;
    const Job job = m_next;
    m_hasNext = false;
    m_next = Job();
    if (job.seq != m_seq)
        return;
    const Backend backend = backendFor(sampleText(job.request), job.request.target);
    if (backend == Backend::None) {
        if (job.done)
            job.done(QString(), QStringList(), unavailableError(job.request), false);
        beginNext();
        return;
    }
    if (backend == Backend::Remote) {
        startRemote(job);
        return;
    }
    const QString pack = TranslationModels::packForText(sampleText(job.request), job.request.target);
    startLocal(job, pack, TranslationModels::packDir(pack));
}
