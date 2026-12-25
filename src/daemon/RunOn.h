#pragma once

#include <QFutureWatcher>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <functional>
#include <utility>

namespace clipitto {

// Runs `work` on `pool` and hands its result to `then` on `context`'s thread (dropped if
// `context` is gone by then).
template <typename Result>
void runOn(QThreadPool* pool, QObject* context, std::function<Result()> work, std::function<void(Result)> then)
{
    auto* watcher = new QFutureWatcher<Result>(context);
    QObject::connect(watcher, &QFutureWatcherBase::finished, context, [watcher, then = std::move(then)] {
        QFuture<Result> future = watcher->future();
        then(future.takeResult()); // taken, not copied: it may be a key
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(pool, std::move(work)));
}

} // namespace clipitto
