#include "thread_pool.h"

#include <iostream>

ThreadPool::ThreadPool(int thread_count)
    : stopping_(false) {
    if (thread_count <= 0) {
        thread_count = 1;
    }
    for (int i = 0; i < thread_count; ++i) {
        workers_.push_back(std::thread(&ThreadPool::WorkerLoop, this));
    }
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    cond_.notify_all();

    for (std::size_t i = 0; i < workers_.size(); ++i) {
        if (workers_[i].joinable()) {
            workers_[i].join();
        }
    }
}

void ThreadPool::Enqueue(const std::function<void()>& task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        tasks_.push(task);
    }
    cond_.notify_one();
}

void ThreadPool::WorkerLoop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cond_.wait(lock, [this]() {
                return stopping_ || !tasks_.empty();
            });

            if (stopping_ && tasks_.empty()) {
                return;
            }

            task = tasks_.front();
            tasks_.pop();
        }

        try {
            task();
        } catch (const std::exception& e) {
            std::cerr << "ThreadPool task exception: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "ThreadPool task unknown exception" << std::endl;
        }
    }
}

