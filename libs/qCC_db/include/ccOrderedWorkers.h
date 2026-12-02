#pragma once

// ##########################################################################
// #                                                                        #
// #                               QCC_DB                                   #
// #                                                                        #
// #  This program is free software; you can redistribute it and/or modify  #
// #  it under the terms of the GNU Library General Public License as       #
// #  published by the Free Software Foundation; version 2 or later of the  #
// #  License.                                                              #
// #                                                                        #
// #  This program is distributed in the hope that it will be useful,       #
// #  but WITHOUT ANY WARRANTY; without even the implied warranty of        #
// #  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the          #
// #  GNU General Public License for more details.                          #
// #                                                                        #
// ##########################################################################

// System
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

//! Tasks that run on worker threads and give their results in the order they were pushed (#188)
/** For a stream cut into pieces: each piece is worked on any thread, and the results are used in the order of the
    stream. One thread (the owner) calls push() and take(); the tasks run on the worker threads.
    - take() gives the result of the oldest task (nothing when no task is pending). With worker threads, it waits
      for a worker to finish that task. With no worker thread, take() runs the task on the calling thread: every
      task runs there, in order (the same route, no thread).
    - A task that throws: take() throws its exception, on the calling thread.
    - The destructor drops the tasks not started, waits for the running ones and joins the threads: no task runs
      after the object is gone (a task may refer to what lives longer than this object).
    - The owner bounds the memory: it pushes only while pending() is small enough.
    'Result' is movable. A worker thread that cannot be started is left out (fewer threads, down to none).
**/
template <class Result>
class ccOrderedWorkers
{
  public:
	//! Starts 'threadCount' worker threads (0: the tasks run in take(), on the calling thread)
	explicit ccOrderedWorkers(unsigned threadCount)
	{
		m_threads.reserve(threadCount);
		for (unsigned i = 0; i < threadCount; ++i)
		{
			try
			{
				m_threads.emplace_back([this]()
				                       { work(); });
			}
			catch (const std::system_error&)
			{
				// no more threads: the tasks run on those started (none started: in take())
				break;
			}
		}
	}

	~ccOrderedWorkers()
	{
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_stop = true;
		}
		m_workReady.notify_all();
		for (std::thread& thread : m_threads)
		{
			thread.join();
		}
	}

	ccOrderedWorkers(const ccOrderedWorkers&)            = delete;
	ccOrderedWorkers& operator=(const ccOrderedWorkers&) = delete;

	//! Number of worker threads started
	unsigned threadCount() const noexcept
	{
		return static_cast<unsigned>(m_threads.size());
	}

	//! Adds a task: 'task()' gives a Result. It runs once at most: on a worker thread, or in take() if there is none.
	template <class Task>
	void push(Task&& task)
	{
		std::unique_ptr<Job> job = std::make_unique<TaskJob<std::decay_t<Task>>>(std::forward<Task>(task));
		{
			std::lock_guard<std::mutex> lock(m_mutex);
			m_jobs.push_back(std::move(job));
		}
		m_workReady.notify_one();
	}

	//! Number of tasks pushed and not taken
	std::size_t pending() const
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		return m_jobs.size();
	}

	//! Gives the result of the oldest task (waits for it; no worker thread: runs it here); nothing if none is pending
	std::optional<Result> take()
	{
		std::unique_ptr<Job> job;
		{
			std::unique_lock<std::mutex> lock(m_mutex);
			if (m_jobs.empty())
			{
				return std::nullopt;
			}
			if (m_threads.empty())
			{
				// no worker thread: it runs here
				job = std::move(m_jobs.front());
				m_jobs.pop_front();
				lock.unlock();
				return job->run();
			}
			Job* oldest = m_jobs.front().get();
			m_jobDone.wait(lock, [oldest]()
			               { return oldest->done; });
			job = std::move(m_jobs.front());
			m_jobs.pop_front();
			--m_started;
		}
		if (job->error)
		{
			std::rethrow_exception(job->error);
		}
		return std::move(job->result);
	}

  private:
	struct Job
	{
		virtual ~Job()       = default;
		virtual Result run() = 0;

		// written by the worker that runs the job, read under the mutex once 'done' is set
		std::optional<Result> result;
		std::exception_ptr    error;
		bool                  done = false;
	};

	template <class Task>
	struct TaskJob : Job
	{
		explicit TaskJob(Task&& t)
		    : task(std::move(t))
		{
		}
		explicit TaskJob(const Task& t)
		    : task(t)
		{
		}
		Result run() override
		{
			return task();
		}
		Task task;
	};

	//! A worker thread: runs the oldest task not started, until the object is destroyed
	void work()
	{
		std::unique_lock<std::mutex> lock(m_mutex);
		while (true)
		{
			m_workReady.wait(lock, [this]()
			                 { return m_stop || m_started < m_jobs.size(); });
			if (m_stop)
			{
				return;
			}
			// the jobs started are the first ones of the queue: a job stays in the queue until take() gives its result
			Job* job = m_jobs[m_started++].get();
			lock.unlock();
			std::optional<Result> result;
			std::exception_ptr    error;
			try
			{
				result.emplace(job->run());
			}
			catch (...)
			{
				error = std::current_exception();
			}
			lock.lock();
			job->result = std::move(result);
			job->error  = error;
			job->done   = true;
			m_jobDone.notify_all();
		}
	}

	mutable std::mutex               m_mutex;
	std::condition_variable          m_workReady;
	std::condition_variable          m_jobDone;
	std::deque<std::unique_ptr<Job>> m_jobs;        //!< the tasks pushed and not taken, oldest first
	std::size_t                      m_started = 0; //!< the first 'm_started' jobs of the queue are with a worker
	bool                             m_stop    = false;
	std::vector<std::thread>         m_threads; //!< last member: the threads start when the rest is ready
};
