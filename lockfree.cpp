#include <array>
#include <atomic>
#include <cstddef>
#include <pthread.h>
#include <pthread/qos.h>
#include <stdexcept>
#include <thread>

#include <mach/mach.h>
#include <mach/thread_policy.h>

#include <benchmark/benchmark.h>

static void pinThread(int cpu) {
    thread_affinity_policy_data_t policy = {cpu};
    thread_policy_set(pthread_mach_thread_np(pthread_self()),
                      THREAD_AFFINITY_POLICY,
                      (thread_policy_t)&policy,
                      THREAD_AFFINITY_POLICY_COUNT);
}

template <typename T, std::size_t N>
class Buffer {
    std::array<T, N> buffer;
    alignas(std::hardware_destructive_interference_size) std::atomic_size_t head{
      0};
    alignas(std::hardware_destructive_interference_size) std::size_t head_cached{
        0};
    alignas(std::hardware_destructive_interference_size) std::atomic_size_t tail{
        0};
    alignas(std::hardware_destructive_interference_size) std::size_t tail_cached{
        0};
    
    public:
      bool push(const T& value) noexcept {
        const auto cur_head = head.load(std::memory_order_relaxed);
        auto next_head = cur_head + 1;
        if (next_head == buffer.size()) [[unlikely]] {
            next_head = 0;
        }
        if (next_head == tail_cached) [[unlikely]] {
            tail_cached = tail.load(std::memory_order_acquire);
            if (next_head == tail_cached){
                return false;
            }
        }
        buffer[cur_head] = value;
        head.store(next_head, std::memory_order_release);
        return true;
      }

      bool pop(T& value) noexcept {
        const auto cur_tail = tail.load(std::memory_order_relaxed);
        if (cur_tail == head_cached) [[unlikely]] {
            head_cached = head.load(std::memory_order_acquire);
            if (cur_tail == head_cached){
                return false;
            }
        }
        value = buffer[cur_tail];
        auto next_tail = cur_tail + 1;
        if (next_tail == buffer.size()) [[unlikely]] {
            next_tail = 0;
        }
        tail.store(next_tail, std::memory_order_release);
        return true;
      }   
};

template <typename RingBuffer>
static void BM_RingBuffer(benchmark::State& state) {
    const int num_iters = static_cast<int>(state.range(0));
    for (auto _ : state) {
        auto ring_buffer = RingBuffer{};
        auto consumer = std::thread([&] {
            pinThread(2);
            for (auto i = 0; i < num_iters; ++i) {
                int value = 0;
                while (!ring_buffer.pop(value));
                if (value != i) {
                    throw std::runtime_error("Values not matching");
                }
                benchmark::DoNotOptimize(value);
            }
        });
        pinThread(3);
        for (auto i = 0; i < num_iters; ++i) {
            while (!ring_buffer.push(i));
        }
        consumer.join();
    }
    state.SetItemsProcessed(state.iterations() * num_iters);
}
 
BENCHMARK(BM_RingBuffer<Buffer<int, 1024>>)->Arg(100'000'000)->UseRealTime();
 
BENCHMARK_MAIN();
