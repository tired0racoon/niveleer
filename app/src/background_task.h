// One job at a time on a worker thread, for slow work that follows the
// document (print checks, textured previews). A newer request replaces one
// that waits; the result of a job that was overtaken by a newer request is
// dropped, so what arrives in the window always belongs to the latest state.
// SPDX-License-Identifier: MIT
#pragma once

#include <QElapsedTimer>
#include <QMetaObject>
#include <QObject>

#include <functional>
#include <optional>
#include <thread>
#include <utility>

namespace modeler::app {

class BackgroundTask : public QObject {
public:
    // Runs on the worker thread and returns what to do with its result in the
    // window's thread (called only when no newer job was submitted meanwhile).
    using Job = std::function<std::function<void()>()>;

    explicit BackgroundTask(QObject* parent = nullptr) : QObject(parent) {}
    ~BackgroundTask() override {
        pending_.reset();
        if (thread_.joinable()) thread_.join();
    }

    void submit(Job job) {
        ++generation_;
        pending_ = std::move(job);
        if (!running_) startNext();
        else if (onStateChanged) onStateChanged();
    }
    // Drops a waiting job and the result of the running one.
    void cancel() {
        ++generation_;
        pending_.reset();
        if (onStateChanged) onStateChanged();
    }
    bool busy() const { return running_ || pending_.has_value(); }
    qint64 elapsedMs() const { return running_ ? clock_.elapsed() : 0; }
    // Called when a job starts or ends (in the window's thread).
    std::function<void()> onStateChanged;

private:
    void startNext() {
        if (!pending_) {
            if (onStateChanged) onStateChanged();
            return;
        }
        Job job = std::move(*pending_);
        pending_.reset();
        running_ = true;
        clock_.start();
        const quint64 gen = generation_;
        if (thread_.joinable()) thread_.join();
        thread_ = std::thread([this, job = std::move(job), gen] {
            std::function<void()> done;
            try {
                done = job();
            } catch (...) {
                done = {};
            }
            QMetaObject::invokeMethod(
                this,
                [this, done = std::move(done), gen] {
                    if (thread_.joinable()) thread_.join();
                    running_ = false;
                    if (gen == generation_ && done) done();
                    startNext();
                },
                Qt::QueuedConnection);
        });
        if (onStateChanged) onStateChanged();
    }

    std::thread thread_;
    std::optional<Job> pending_;
    bool running_ = false;
    quint64 generation_ = 0;
    QElapsedTimer clock_;
};

}  // namespace modeler::app
