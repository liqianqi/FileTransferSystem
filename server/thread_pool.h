#pragma once

#include <thread>
#include <vector>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <functional>

// 一个尽量通俗易懂的线程池实现
class ThreadPool {
public:
    explicit ThreadPool(int thread_count);
    ~ThreadPool();

    // 提交一个任务，任务是一个无参数、无返回值的函数
    void Enqueue(const std::function<void()>& task);

private:
    void WorkerLoop();

    std::vector<std::thread> workers_;
    std::queue<std::function<void()> > tasks_;
    std::mutex mutex_;
    std::condition_variable cond_;
    bool stopping_;
};

