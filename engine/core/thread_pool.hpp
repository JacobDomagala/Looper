#pragma once

#include "utils/assert.hpp"

#include <condition_variable>
#include <functional>
#include <future>
#include <mutex>
#include <queue>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace looper {
class ThreadPool
{
 public:
   explicit ThreadPool(size_t threads);
   ~ThreadPool();

   template < class F, class... Args >
   auto
   enqueue(F&& f, Args&&... args)
   {
      using return_type = std::invoke_result_t< F, Args... >;

      auto task = std::make_shared< std::packaged_task< return_type() > >(
         [func = std::forward< F >(f),
          capturedArgs = std::make_tuple(std::forward< Args >(args)...)]() mutable {
            return std::apply(func, capturedArgs);
         });

      std::future< return_type > res = task->get_future();
      {
         const std::unique_lock< std::mutex > lock(queueMutex_);

         utils::Assert(!stop_, "enqueue on stopped ThreadPool");

         tasks_.emplace([task] { (*task)(); });
      }
      condition_.notify_one();
      return res;
   }

 private:
   // need to keep track of threads so we can join them
   std::vector< std::thread > workers_ = {};
   // the task queue
   std::queue< std::function< void() > > tasks_ = {};

   // synchronization
   std::mutex queueMutex_ = {};
   std::condition_variable condition_ = {};
   bool stop_ = false;
};

} // namespace looper