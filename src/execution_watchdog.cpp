#include "execution_watchdog.hpp"

#include <cstddef>
#include <utility>

namespace sss::wasm
{
    ExecutionWatchdog::ExecutionWatchdog()
        : m_mutex(),
          m_condition(),
          m_fired_condition(),
          m_next_token(1U),
          m_firing_token(0U),
          m_stopping(false),
          m_entries(),
          m_worker_thread(&ExecutionWatchdog::run_loop, this)
    {
    }

    ExecutionWatchdog::~ExecutionWatchdog()
    {
        {
            std::lock_guard<std::mutex> lock(this->m_mutex);
            this->m_stopping = true;
            this->m_condition.notify_all();
        }

        if (this->m_worker_thread.joinable())
            this->m_worker_thread.join();
    }

    uint64_t ExecutionWatchdog::schedule(std::chrono::steady_clock::time_point const deadline, std::function<void()> callback)
    {
        std::lock_guard<std::mutex> lock(this->m_mutex);
        uint64_t const token = this->m_next_token;
        ++this->m_next_token;
        this->m_entries.push_back(WatchdogEntry{token, deadline, std::move(callback)});
        this->m_condition.notify_one();
        return token;
    }

    void ExecutionWatchdog::cancel(uint64_t const token) noexcept
    {
        if (token == 0U)
            return;

        std::unique_lock<std::mutex> lock(this->m_mutex);
        for (size_t index = 0U; index < this->m_entries.size(); ++index)
        {
            if (this->m_entries[index].token == token)
            {
                this->m_entries.erase(this->m_entries.begin() + static_cast<ptrdiff_t>(index));
                break;
            }
        }

        while (this->m_firing_token == token)
            this->m_fired_condition.wait(lock);
    }

    void ExecutionWatchdog::run_loop()
    {
        std::unique_lock<std::mutex> lock(this->m_mutex);
        while (true)
        {
            if (this->m_stopping)
                return;

            if (this->m_entries.empty())
            {
                this->m_condition.wait(lock,
                                       [this]()
                                       {
                                           return (this->m_stopping || !this->m_entries.empty());
                                       });
                continue;
            }

            size_t earliest_index = 0U;
            for (size_t candidate_index = 1U; candidate_index < this->m_entries.size(); ++candidate_index)
                if (this->m_entries[candidate_index].deadline < this->m_entries[earliest_index].deadline)
                    earliest_index = candidate_index;

            std::chrono::steady_clock::time_point const now = std::chrono::steady_clock::now();
            if (this->m_entries[earliest_index].deadline > now)
            {
                std::chrono::steady_clock::time_point const next_deadline = this->m_entries[earliest_index].deadline;
                this->m_condition.wait_until(lock, next_deadline);
                continue;
            }

            uint64_t const entry_token = this->m_entries[earliest_index].token;
            std::function<void()> callback = std::move(this->m_entries[earliest_index].callback);
            this->m_entries.erase(this->m_entries.begin() + static_cast<ptrdiff_t>(earliest_index));

            this->m_firing_token = entry_token;
            lock.unlock();

            try
            {
                if (callback)
                    callback();
            }
            catch (...)
            {
            }

            lock.lock();
            this->m_firing_token = 0U;
            this->m_fired_condition.notify_all();
        }
    }
} // namespace sss::wasm
