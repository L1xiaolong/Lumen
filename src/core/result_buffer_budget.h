#pragma once

#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>
#include <functional>
#include <memory>
#include <vector>
#include <algorithm>

namespace mvpview {

// Bounds decoded results awaiting GUI submission, including queued invokeMethod
// deliveries. Workers wait; the GUI only releases reservations. One oversized
// result can enter an empty budget so explicit full-resolution requests still work.
class ResultBufferBudget final : public std::enable_shared_from_this<ResultBufferBudget> {
public:
    class Reservation final {
    public:
        Reservation(const Reservation&) = delete;
        Reservation& operator=(const Reservation&) = delete;
        ~Reservation() { if (bytes_ > 0) owner_->release(bytes_); }
    private:
        friend class ResultBufferBudget;
        Reservation(std::shared_ptr<ResultBufferBudget> owner, qsizetype bytes)
            : owner_(std::move(owner)), bytes_(bytes) {}
        std::shared_ptr<ResultBufferBudget> owner_;
        qsizetype bytes_;
    };

    explicit ResultBufferBudget(qsizetype maximumBytes) : maximumBytes_(qMax<qsizetype>(1, maximumBytes)) {}
    std::shared_ptr<Reservation> reserve(qsizetype bytes, const std::function<bool()>& cancelled,
                                         std::function<int()> priority = [] { return 0; }) {
        bytes = qMax<qsizetype>(0, bytes);
        // Allocate the token/control block before admitting bytes. If allocation
        // throws under pressure, no credits are leaked and future work can run.
        auto reservation = std::shared_ptr<Reservation>(new Reservation(shared_from_this(), 0));
        QMutexLocker lock(&mutex_);
        Waiter waiter{std::move(priority)};
        queue_.push_back(&waiter);
        struct QueueGuard {
            std::vector<Waiter*>& queue;
            QWaitCondition& changed;
            Waiter* entry;
            ~QueueGuard() {
                const auto it = std::find(queue.begin(), queue.end(), entry);
                if (it != queue.end()) queue.erase(it);
                changed.wakeAll();
            }
        } queueGuard{queue_, changed_, &waiter};
        const auto eligible = [&] {
            const int ownPriority = waiter.priority();
            bool preceding = true;
            for (auto* queued : queue_) {
                if (queued == &waiter) { preceding = false; continue; }
                const int queuedPriority = queued->priority();
                if (queuedPriority > ownPriority || (preceding && queuedPriority == ownPriority)) return false;
            }
            return true;
        };
        while (!closed_ && !cancelled() && (!eligible() || (bytes_ > 0 &&
               (bytes_ >= maximumBytes_ || bytes > maximumBytes_ - bytes_)))) {
            changed_.wait(&mutex_, 25);
        }
        if (closed_ || cancelled()) return {};
        bytes_ += bytes;
        reservation->bytes_ = bytes;
        return reservation;
    }
    void wakeWaiters() {
        QMutexLocker lock(&mutex_);
        changed_.wakeAll();
    }
    void setMaximumBytes(qsizetype bytes) {
        QMutexLocker lock(&mutex_);
        maximumBytes_ = qMax<qsizetype>(1, bytes);
        changed_.wakeAll();
    }
    void close() {
        QMutexLocker lock(&mutex_);
        closed_ = true;
        changed_.wakeAll();
    }
private:
    struct Waiter { std::function<int()> priority; };
    std::vector<Waiter*> queue_;
    void release(qsizetype bytes) {
        QMutexLocker lock(&mutex_);
        bytes_ -= bytes;
        changed_.wakeAll();
    }
    qsizetype maximumBytes_;
    mutable QMutex mutex_;
    QWaitCondition changed_;
    qsizetype bytes_ = 0;
    bool closed_ = false;
};

} // namespace mvpview
