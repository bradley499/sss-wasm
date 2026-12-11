#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace sss::wasm
{
    /**
     * @brief Single background timer thread scheduling deadline callbacks for WebAssembly calls.
     */
    class ExecutionWatchdog
    {
    private:
        /**
         * @brief Pending timeout entry waiting to fire or be cancelled.
         */
        struct WatchdogEntry
        {
            /**
             * @brief Unique monotonic identifier assigned to this scheduled entry.
             */
            uint64_t token = 0U;

            /**
             * @brief Steady clock time point after which callback runs.
             */
            std::chrono::steady_clock::time_point deadline = {};

            /**
             * @brief Action invoked if the deadline expires before cancellation.
             */
            std::function<void()> callback = {};
        };

        /**
         * @brief Background thread loop waiting for scheduled deadlines and running expired callbacks.
         */
        void run_loop();

        /**
         * @brief Mutex protecting m_entries, m_stopping, m_next_token, and m_firing_token.
         */
        std::mutex m_mutex;

        /**
         * @brief Condition variable waking the watchdog thread on schedule changes or shutdown.
         */
        std::condition_variable m_condition;

        /**
         * @brief Condition variable notifying callers waiting for an in-flight callback to finish.
         */
        std::condition_variable m_fired_condition;

        /**
         * @brief Next monotonic registration token returned by schedule.
         */
        uint64_t m_next_token;

        /**
         * @brief Token of the callback currently executing outside m_mutex, or 0 when idle.
         */
        uint64_t m_firing_token;

        /**
         * @brief Flag instructing the background thread to exit cleanly.
         */
        bool m_stopping;

        /**
         * @brief Active scheduled timeout entries.
         */
        std::vector<WatchdogEntry> m_entries;

        /**
         * @brief Dedicated worker thread servicing scheduled deadlines.
         */
        std::thread m_worker_thread;

    public:
        /**
         * @brief Construct and start the background execution watchdog thread.
         */
        explicit ExecutionWatchdog();

        /**
         * @brief Stop and join the background execution watchdog thread.
         */
        ~ExecutionWatchdog();

        ExecutionWatchdog(ExecutionWatchdog const &) = delete;
        ExecutionWatchdog &operator=(ExecutionWatchdog const &) = delete;
        ExecutionWatchdog(ExecutionWatchdog &&) = delete;
        ExecutionWatchdog &operator=(ExecutionWatchdog &&) = delete;

        /**
         * @brief Schedule a one-shot callback to run at or after deadline.
         * @param deadline Target steady clock expiration time point.
         * @param callback Callback invoked if the deadline expires before cancel is called.
         * @returns Unique cancellation token for this entry.
         */
        [[nodiscard]] uint64_t schedule(std::chrono::steady_clock::time_point deadline, std::function<void()> callback);

        /**
         * @brief Cancel a scheduled callback and wait until any active firing of it finishes.
         * @param token Cancellation token previously returned by schedule.
         */
        void cancel(uint64_t token) noexcept;
    };
} // namespace sss::wasm
