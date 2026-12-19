// C++ only. Minimal std::mutex / condition_variable / thread on top of pthread,
// for a libstdc++ that was built without gthreads (_GLIBCXX_HAS_GTHREADS undefined).
#ifndef PS3_STD_THREADS_H
#define PS3_STD_THREADS_H
#ifdef __cplusplus

// Block libstdc++'s own (empty/partial) versions of these headers.
#define _GLIBCXX_MUTEX 1
#define _GLIBCXX_MUTEX_H 1
#define _GLIBCXX_THREAD 1
#define _GLIBCXX_CONDITION_VARIABLE 1

#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <stdint.h>
#include <chrono>
#include <functional>
#include <memory>
#include <utility>
#include <system_error>
#include <cstdlib>
#ifdef __PS3__
#include <sys/systime.h>   // sysUsleep
#include <sys/thread.h>    // sysThreadYield
#else
#include <sched.h>
#include <unistd.h>
#endif

namespace std {

struct defer_lock_t { explicit defer_lock_t() = default; };
struct try_to_lock_t { explicit try_to_lock_t() = default; };
struct adopt_lock_t { explicit adopt_lock_t() = default; };
constexpr defer_lock_t defer_lock{};
constexpr try_to_lock_t try_to_lock{};
constexpr adopt_lock_t adopt_lock{};

class mutex {
	pthread_mutex_t m_;
public:
	mutex() noexcept { pthread_mutex_init(&m_, nullptr); }
	~mutex() { pthread_mutex_destroy(&m_); }
	mutex(const mutex &) = delete;
	mutex &operator=(const mutex &) = delete;
	void lock() { pthread_mutex_lock(&m_); }
	bool try_lock() noexcept { return pthread_mutex_trylock(&m_) == 0; }
	void unlock() { pthread_mutex_unlock(&m_); }
	pthread_mutex_t *native_handle() { return &m_; }
};

// Implemented by hand so we do not depend on PTHREAD_MUTEX_RECURSIVE support.
class recursive_mutex {
	pthread_mutex_t m_;
	uintptr_t owner_ = 0;
	unsigned count_ = 0;
public:
	recursive_mutex() noexcept { pthread_mutex_init(&m_, nullptr); }
	~recursive_mutex() { pthread_mutex_destroy(&m_); }
	recursive_mutex(const recursive_mutex &) = delete;
	recursive_mutex &operator=(const recursive_mutex &) = delete;
	void lock() {
		uintptr_t self = (uintptr_t)pthread_self();
		if (__atomic_load_n(&count_, __ATOMIC_ACQUIRE) > 0 &&
				__atomic_load_n(&owner_, __ATOMIC_RELAXED) == self) {
			__atomic_add_fetch(&count_, 1u, __ATOMIC_ACQ_REL);
			return;
		}
		pthread_mutex_lock(&m_);
		__atomic_store_n(&owner_, self, __ATOMIC_RELAXED);
		__atomic_store_n(&count_, 1u, __ATOMIC_RELEASE);
	}
	bool try_lock() noexcept {
		uintptr_t self = (uintptr_t)pthread_self();
		if (__atomic_load_n(&count_, __ATOMIC_ACQUIRE) > 0 &&
				__atomic_load_n(&owner_, __ATOMIC_RELAXED) == self) {
			__atomic_add_fetch(&count_, 1u, __ATOMIC_ACQ_REL);
			return true;
		}
		if (pthread_mutex_trylock(&m_) != 0)
			return false;
		__atomic_store_n(&owner_, self, __ATOMIC_RELAXED);
		__atomic_store_n(&count_, 1u, __ATOMIC_RELEASE);
		return true;
	}
	void unlock() {
		if (__atomic_sub_fetch(&count_, 1u, __ATOMIC_ACQ_REL) == 0) {
			__atomic_store_n(&owner_, (uintptr_t)0, __ATOMIC_RELAXED);
			pthread_mutex_unlock(&m_);
		}
	}
};

template <class M>
class lock_guard {
	M &m_;
public:
	explicit lock_guard(M &m) : m_(m) { m_.lock(); }
	lock_guard(M &m, adopt_lock_t) : m_(m) {}
	~lock_guard() { m_.unlock(); }
	lock_guard(const lock_guard &) = delete;
	lock_guard &operator=(const lock_guard &) = delete;
};

template <class M>
class unique_lock {
	M *m_ = nullptr;
	bool owns_ = false;
public:
	unique_lock() noexcept = default;
	explicit unique_lock(M &m) : m_(&m) { m_->lock(); owns_ = true; }
	unique_lock(M &m, defer_lock_t) noexcept : m_(&m) {}
	unique_lock(M &m, try_to_lock_t) : m_(&m), owns_(m.try_lock()) {}
	unique_lock(M &m, adopt_lock_t) : m_(&m), owns_(true) {}
	unique_lock(unique_lock &&o) noexcept : m_(o.m_), owns_(o.owns_) { o.m_ = nullptr; o.owns_ = false; }
	unique_lock &operator=(unique_lock &&o) {
		if (owns_) m_->unlock();
		m_ = o.m_; owns_ = o.owns_; o.m_ = nullptr; o.owns_ = false;
		return *this;
	}
	~unique_lock() { if (owns_) m_->unlock(); }
	unique_lock(const unique_lock &) = delete;
	unique_lock &operator=(const unique_lock &) = delete;
	void lock() { m_->lock(); owns_ = true; }
	bool try_lock() { owns_ = m_->try_lock(); return owns_; }
	void unlock() { m_->unlock(); owns_ = false; }
	M *release() noexcept { M *r = m_; m_ = nullptr; owns_ = false; return r; }
	bool owns_lock() const noexcept { return owns_; }
	explicit operator bool() const noexcept { return owns_; }
	M *mutex() const noexcept { return m_; }
	void swap(unique_lock &o) noexcept { std::swap(m_, o.m_); std::swap(owns_, o.owns_); }
};

enum class cv_status { no_timeout, timeout };

class condition_variable {
	pthread_cond_t c_;
public:
	condition_variable() { pthread_cond_init(&c_, nullptr); }
	~condition_variable() { pthread_cond_destroy(&c_); }
	condition_variable(const condition_variable &) = delete;
	condition_variable &operator=(const condition_variable &) = delete;
	void notify_one() noexcept { pthread_cond_signal(&c_); }
	void notify_all() noexcept { pthread_cond_broadcast(&c_); }
	void wait(unique_lock<mutex> &lk) { pthread_cond_wait(&c_, lk.mutex()->native_handle()); }
	template <class Pred>
	void wait(unique_lock<mutex> &lk, Pred pred) { while (!pred()) wait(lk); }

	template <class Rep, class Period>
	cv_status wait_for(unique_lock<mutex> &lk, const chrono::duration<Rep, Period> &d) {
		timespec ts;
		clock_gettime(CLOCK_REALTIME, &ts);
		long long ns = chrono::duration_cast<chrono::nanoseconds>(d).count();
		if (ns < 0) ns = 0;
		long long total = (long long)ts.tv_nsec + ns % 1000000000LL;
		ts.tv_sec += (time_t)(ns / 1000000000LL + total / 1000000000LL);
		ts.tv_nsec = (long)(total % 1000000000LL);
		int r = pthread_cond_timedwait(&c_, lk.mutex()->native_handle(), &ts);
		return r == ETIMEDOUT ? cv_status::timeout : cv_status::no_timeout;
	}
	template <class Rep, class Period, class Pred>
	bool wait_for(unique_lock<mutex> &lk, const chrono::duration<Rep, Period> &d, Pred pred) {
		auto end = chrono::steady_clock::now() + chrono::duration_cast<chrono::nanoseconds>(d);
		while (!pred()) {
			auto now = chrono::steady_clock::now();
			if (now >= end)
				return pred();
			wait_for(lk, end - now);
		}
		return true;
	}
};

class thread {
	pthread_t t_;
	bool joinable_ = false;
	static void *entry(void *p) {
		std::unique_ptr<function<void()>> fn(static_cast<function<void()> *>(p));
		(*fn)();
		return nullptr;
	}
public:
	class id {
		uintptr_t v_ = 0;
	public:
		id() noexcept = default;
		explicit id(uintptr_t v) noexcept : v_(v) {}
		friend bool operator==(id a, id b) noexcept { return a.v_ == b.v_; }
		friend bool operator!=(id a, id b) noexcept { return a.v_ != b.v_; }
		friend bool operator<(id a, id b) noexcept { return a.v_ < b.v_; }
		uintptr_t value() const noexcept { return v_; }
	};

	thread() noexcept = default;
	template <class F, class... Args>
	explicit thread(F &&f, Args &&...args) {
		auto *fn = new function<void()>(bind(std::forward<F>(f), std::forward<Args>(args)...));
		if (pthread_create(&t_, nullptr, &thread::entry, fn) != 0) {
			delete fn;
			throw system_error(make_error_code(errc::resource_unavailable_try_again));
		}
		joinable_ = true;
	}
	thread(thread &&o) noexcept : t_(o.t_), joinable_(o.joinable_) { o.joinable_ = false; }
	thread &operator=(thread &&o) noexcept {
		if (joinable_) std::abort();
		t_ = o.t_; joinable_ = o.joinable_; o.joinable_ = false;
		return *this;
	}
	thread(const thread &) = delete;
	thread &operator=(const thread &) = delete;
	~thread() { if (joinable_) std::abort(); }
	bool joinable() const noexcept { return joinable_; }
	void join() { pthread_join(t_, nullptr); joinable_ = false; }
	void detach() { pthread_detach(t_); joinable_ = false; }
	id get_id() const noexcept { return joinable_ ? id((uintptr_t)t_) : id(); }
	static unsigned hardware_concurrency() noexcept { return 2; }  // PS3: 2 PPU hardware threads
};

namespace this_thread {
inline thread::id get_id() noexcept { return thread::id((uintptr_t)pthread_self()); }
inline void yield() noexcept {
#ifdef __PS3__
	sysThreadYield();
#else
	sched_yield();
#endif
}
template <class Rep, class Period>
void sleep_for(const chrono::duration<Rep, Period> &d) {
	long long us = chrono::duration_cast<chrono::microseconds>(d).count();
	if (us <= 0) { yield(); return; }
#ifdef __PS3__
	sysUsleep((u32)us);
#else
	::usleep((useconds_t)us);
#endif
}
template <class Clock, class Dur>
void sleep_until(const chrono::time_point<Clock, Dur> &tp) { sleep_for(tp - Clock::now()); }
} // namespace this_thread

} // namespace std

#endif // __cplusplus
#endif // PS3_STD_THREADS_H
