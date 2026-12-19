// C++ only. Minimal std::mutex / condition_variable / thread on top of pthread,
// for a libstdc++ that was built without gthreads (_GLIBCXX_HAS_GTHREADS undefined).
//
// v2: no assumptions about the layout of pthread_t (it is a struct on PS3) and
// no clock_gettime(): timed waits poll with sysUsleep instead of using absolute time.
#ifndef PS3_STD_THREADS_H
#define PS3_STD_THREADS_H
#ifdef __cplusplus

// Block libstdc++'s own (empty/partial) versions of these headers.
// Newlib may expose SCHED_OTHER as a macro before sched.h declares its enum.
// Remove that macro so the PS3 pthread/sched headers can declare the enum safely.
#ifdef SCHED_OTHER
#undef SCHED_OTHER
#endif
#ifdef SCHED_FIFO
#undef SCHED_FIFO
#endif
#ifdef SCHED_RR
#undef SCHED_RR
#endif
#define _GLIBCXX_MUTEX 1
#define _GLIBCXX_MUTEX_H 1
#define _GLIBCXX_THREAD 1
#define _GLIBCXX_CONDITION_VARIABLE 1
#define _GLIBCXX_SHARED_MUTEX 1

#include <pthread.h>
#include <stdint.h>
#include <chrono>
#include <functional>
#include <memory>
#include <ostream>
#include <utility>
#include <system_error>
#include <cstdlib>
#ifdef __PS3__
#include <sys/systime.h>   // sysUsleep
#include <sys/thread.h>    // sysThreadYield
#else
#include <unistd.h>
#include <sched.h>
#endif

namespace ps3_thr {

inline void sleep_us(long long us) {
	if (us <= 0) return;
#ifdef __PS3__
	sysUsleep((u32)us);
#else
	::usleep((useconds_t)us);
#endif
}

inline void yield_now() {
#ifdef __PS3__
	sysThreadYield();
#else
	sched_yield();
#endif
}

// Our own small thread ids, stored in thread-specific data.
inline pthread_key_t &id_key() { static pthread_key_t k; return k; }
inline pthread_once_t &id_once() { static pthread_once_t o = PTHREAD_ONCE_INIT; return o; }
inline void id_make_key() { pthread_key_create(&id_key(), nullptr); }
inline uintptr_t &id_counter() { static uintptr_t c = 0; return c; }
inline uintptr_t new_id() { return __atomic_add_fetch(&id_counter(), (uintptr_t)1, __ATOMIC_RELAXED); }
inline void set_current_id(uintptr_t id) {
	pthread_once(&id_once(), id_make_key);
	pthread_setspecific(id_key(), (void *)id);
}
inline uintptr_t current_id() {
	pthread_once(&id_once(), id_make_key);
	void *v = pthread_getspecific(id_key());
	if (!v) { // a thread we did not create (e.g. the main thread)
		uintptr_t id = new_id();
		pthread_setspecific(id_key(), (void *)id);
		return id;
	}
	return (uintptr_t)v;
}

} // namespace ps3_thr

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

 // A conservative shared mutex for the PS3 pthread port. Readers are serialized
 // as well as writers, preserving correctness without relying on pthread_rwlock_t.
 class shared_mutex {
  pthread_mutex_t m_;
 public:
  shared_mutex() noexcept { pthread_mutex_init(&m_, nullptr); }
  ~shared_mutex() { pthread_mutex_destroy(&m_); }
  shared_mutex(const shared_mutex &) = delete;
  shared_mutex &operator=(const shared_mutex &) = delete;
  void lock() { pthread_mutex_lock(&m_); }
  bool try_lock() noexcept { return pthread_mutex_trylock(&m_) == 0; }
  void unlock() { pthread_mutex_unlock(&m_); }
  void lock_shared() { lock(); }
  bool try_lock_shared() noexcept { return try_lock(); }
  void unlock_shared() { unlock(); }
 };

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
		uintptr_t self = ps3_thr::current_id();
		if (__atomic_load_n(&count_, __ATOMIC_ACQUIRE) > 0 &&
				__atomic_load_n(&owner_, __ATOMIC_RELAXED) == self) {
			__atomic_add_fetch(&count_, 1u, __ATOMIC_RELAXED);
			return;
		}
		pthread_mutex_lock(&m_);
		__atomic_store_n(&owner_, self, __ATOMIC_RELAXED);
		__atomic_store_n(&count_, 1u, __ATOMIC_RELEASE);
	}
	bool try_lock() noexcept {
		uintptr_t self = ps3_thr::current_id();
		if (__atomic_load_n(&count_, __ATOMIC_ACQUIRE) > 0 &&
				__atomic_load_n(&owner_, __ATOMIC_RELAXED) == self) {
			__atomic_add_fetch(&count_, 1u, __ATOMIC_RELAXED);
			return true;
		}
		if (pthread_mutex_trylock(&m_) != 0)
			return false;
		__atomic_store_n(&owner_, self, __ATOMIC_RELAXED);
		__atomic_store_n(&count_, 1u, __ATOMIC_RELEASE);
		return true;
	}
	void unlock() {
		if (__atomic_sub_fetch(&count_, 1u, __ATOMIC_RELEASE) == 0) {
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


template <class M>
class shared_lock {
 M *m_ = nullptr;
 bool owns_ = false;
public:
 shared_lock() noexcept = default;
 explicit shared_lock(M &m) : m_(&m), owns_(true) { m_->lock_shared(); }
 shared_lock(M &m, defer_lock_t) noexcept : m_(&m) {}
 shared_lock(M &m, try_to_lock_t) : m_(&m), owns_(m.try_lock_shared()) {}
 shared_lock(M &m, adopt_lock_t) noexcept : m_(&m), owns_(true) {}
 shared_lock(shared_lock &&o) noexcept : m_(o.m_), owns_(o.owns_) { o.m_ = nullptr; o.owns_ = false; }
 shared_lock &operator=(shared_lock &&o) {
  if (owns_) m_->unlock_shared();
  m_ = o.m_; owns_ = o.owns_; o.m_ = nullptr; o.owns_ = false;
  return *this;
 }
 ~shared_lock() { if (owns_) m_->unlock_shared(); }
 shared_lock(const shared_lock &) = delete;
 shared_lock &operator=(const shared_lock &) = delete;
 void lock() { m_->lock_shared(); owns_ = true; }
 bool try_lock() { owns_ = m_->try_lock_shared(); return owns_; }
 void unlock() { m_->unlock_shared(); owns_ = false; }
 M *release() noexcept { M *r = m_; m_ = nullptr; owns_ = false; return r; }
 bool owns_lock() const noexcept { return owns_; }
 explicit operator bool() const noexcept { return owns_; }
 M *mutex() const noexcept { return m_; }
 void swap(shared_lock &o) noexcept { std::swap(m_, o.m_); std::swap(owns_, o.owns_); }
};

// Minimal std::once_flag / std::call_once built on the pthread mutex above.
// The flag remains unset if the callable throws, so another call can retry.
class once_flag {
	mutex m_;
	bool done_ = false;
	template <class Callable, class... Args>
	friend void call_once(once_flag &, Callable &&, Args &&...);
public:
	once_flag() noexcept = default;
	once_flag(const once_flag &) = delete;
	once_flag &operator=(const once_flag &) = delete;
};

template <class Callable, class... Args>
void call_once(once_flag &flag, Callable &&callable, Args &&...args) {
	lock_guard<mutex> guard(flag.m_);
	if (!flag.done_) {
		auto fn = bind(std::forward<Callable>(callable), std::forward<Args>(args)...);
		fn();
		flag.done_ = true;
	}
}

enum class cv_status { no_timeout, timeout };

class condition_variable {
	pthread_cond_t c_;
	uintptr_t gen_ = 0; // bumped on every notify; lets timed waits notice a wakeup

	// Timed wait without absolute time: poll in 1 ms steps for a notify.
	// Returns true if notified, false if the time ran out.
	bool wait_us(unique_lock<mutex> &lk, long long &remaining_us) {
		uintptr_t g = __atomic_load_n(&gen_, __ATOMIC_SEQ_CST);
		lk.unlock();
		bool notified = false;
		while (remaining_us > 0) {
			long long step = remaining_us < 1000 ? remaining_us : 1000;
			ps3_thr::sleep_us(step);
			remaining_us -= step;
			if (__atomic_load_n(&gen_, __ATOMIC_SEQ_CST) != g) {
				notified = true;
				break;
			}
		}
		lk.lock();
		return notified;
	}
public:
	condition_variable() { pthread_cond_init(&c_, nullptr); }
	~condition_variable() { pthread_cond_destroy(&c_); }
	condition_variable(const condition_variable &) = delete;
	condition_variable &operator=(const condition_variable &) = delete;

	void notify_one() noexcept {
		__atomic_add_fetch(&gen_, (uintptr_t)1, __ATOMIC_SEQ_CST);
		pthread_cond_signal(&c_);
	}
	void notify_all() noexcept {
		__atomic_add_fetch(&gen_, (uintptr_t)1, __ATOMIC_SEQ_CST);
		pthread_cond_broadcast(&c_);
	}
	void wait(unique_lock<mutex> &lk) { pthread_cond_wait(&c_, lk.mutex()->native_handle()); }
	template <class Pred>
	void wait(unique_lock<mutex> &lk, Pred pred) { while (!pred()) wait(lk); }

	template <class Rep, class Period>
	cv_status wait_for(unique_lock<mutex> &lk, const chrono::duration<Rep, Period> &d) {
		long long us = chrono::duration_cast<chrono::microseconds>(d).count();
		return wait_us(lk, us) ? cv_status::no_timeout : cv_status::timeout;
	}
	template <class Rep, class Period, class Pred>
	bool wait_for(unique_lock<mutex> &lk, const chrono::duration<Rep, Period> &d, Pred pred) {
		long long remaining = chrono::duration_cast<chrono::microseconds>(d).count();
		while (!pred()) {
			if (remaining <= 0)
				return pred();
			wait_us(lk, remaining);
		}
		return true;
	}
};


class condition_variable_any {
 pthread_mutex_t m_;
 pthread_cond_t c_;
 uintptr_t generation_ = 0;
public:
 condition_variable_any() {
  pthread_mutex_init(&m_, nullptr);
  pthread_cond_init(&c_, nullptr);
 }
 ~condition_variable_any() {
  pthread_cond_destroy(&c_);
  pthread_mutex_destroy(&m_);
 }
 condition_variable_any(const condition_variable_any &) = delete;
 condition_variable_any &operator=(const condition_variable_any &) = delete;
 void notify_one() noexcept {
  pthread_mutex_lock(&m_);
  __atomic_add_fetch(&generation_, (uintptr_t)1, __ATOMIC_SEQ_CST);
  pthread_cond_signal(&c_);
  pthread_mutex_unlock(&m_);
 }
 void notify_all() noexcept {
  pthread_mutex_lock(&m_);
  __atomic_add_fetch(&generation_, (uintptr_t)1, __ATOMIC_SEQ_CST);
  pthread_cond_broadcast(&c_);
  pthread_mutex_unlock(&m_);
 }
 template <class Lock>
 void wait(Lock &lk) {
  pthread_mutex_lock(&m_);
  lk.unlock();
  pthread_cond_wait(&c_, &m_);
  pthread_mutex_unlock(&m_);
  lk.lock();
 }
 template <class Lock, class Pred>
 void wait(Lock &lk, Pred pred) {
  while (!pred()) wait(lk);
 }
 template <class Lock, class Rep, class Period>
 cv_status wait_for(Lock &lk, const chrono::duration<Rep, Period> &d) {
  long long remaining = chrono::duration_cast<chrono::microseconds>(d).count();
  pthread_mutex_lock(&m_);
  uintptr_t g = __atomic_load_n(&generation_, __ATOMIC_SEQ_CST);
  lk.unlock();
  pthread_mutex_unlock(&m_);
  while (remaining > 0 && __atomic_load_n(&generation_, __ATOMIC_SEQ_CST) == g) {
   long long step = remaining < 1000 ? remaining : 1000;
   ps3_thr::sleep_us(step);
   remaining -= step;
  }
  bool notified = __atomic_load_n(&generation_, __ATOMIC_SEQ_CST) != g;
  lk.lock();
  if (!notified)
   notified = __atomic_load_n(&generation_, __ATOMIC_SEQ_CST) != g;
  return notified ? cv_status::no_timeout : cv_status::timeout;
 }
 template <class Lock, class Rep, class Period, class Pred>
 bool wait_for(Lock &lk, const chrono::duration<Rep, Period> &d, Pred pred) {
  auto deadline = chrono::steady_clock::now() + d;
  while (!pred()) {
   auto now = chrono::steady_clock::now();
   if (now >= deadline) return pred();
   wait_for(lk, deadline - now);
  }
  return true;
 }
 template <class Lock, class Clock, class Duration>
 cv_status wait_until(Lock &lk, const chrono::time_point<Clock, Duration> &tp) {
  return wait_for(lk, tp - Clock::now());
 }
 template <class Lock, class Clock, class Duration, class Pred>
 bool wait_until(Lock &lk, const chrono::time_point<Clock, Duration> &tp, Pred pred) {
  while (!pred()) {
   if (Clock::now() >= tp) return pred();
   wait_until(lk, tp);
  }
  return true;
 }
};

class thread {
public:
	using native_handle_type = pthread_t;

private:
	pthread_t t_;
	bool joinable_ = false;
	uintptr_t id_ = 0;

	struct start_data {
		function<void()> fn;
		uintptr_t id;
	};
	static void *entry(void *p) {
		std::unique_ptr<start_data> s(static_cast<start_data *>(p));
		ps3_thr::set_current_id(s->id);
		s->fn();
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
		const uintptr_t new_thread_id = ps3_thr::new_id();
		auto *s = new start_data{function<void()>(bind(std::forward<F>(f), std::forward<Args>(args)...)),
				new_thread_id};
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, 1024 * 1024); // default PS3 stacks are small
		int r = pthread_create(&t_, &attr, &thread::entry, s);
		pthread_attr_destroy(&attr);
		if (r != 0) {
			delete s;
			throw system_error(make_error_code(errc::resource_unavailable_try_again));
		}
		id_ = new_thread_id; // do not touch s here: the new thread may already have freed it
		joinable_ = true;
	}
	thread(thread &&o) noexcept : t_(o.t_), joinable_(o.joinable_), id_(o.id_) { o.joinable_ = false; }
	thread &operator=(thread &&o) noexcept {
		if (joinable_) std::abort();
		t_ = o.t_; joinable_ = o.joinable_; id_ = o.id_; o.joinable_ = false;
		return *this;
	}
	thread(const thread &) = delete;
	thread &operator=(const thread &) = delete;
	~thread() { if (joinable_) std::abort(); }
	bool joinable() const noexcept { return joinable_; }
	native_handle_type native_handle() { return t_; }
	void join() { pthread_join(t_, nullptr); joinable_ = false; }
	void detach() { pthread_detach(t_); joinable_ = false; }
	id get_id() const noexcept { return joinable_ ? id(id_) : id(); }
	static unsigned hardware_concurrency() noexcept { return 2; } // PS3: 2 PPU hardware threads
};

// std::thread::id is used as an unordered_map key by Luanti.
template <>
struct hash<thread::id> {
	size_t operator()(const thread::id &id) const noexcept {
		return static_cast<size_t>(id.value());
	}
};

// Match the standard library's stream support for std::thread::id.
// Luanti prints the current thread id in its assertion diagnostics.
template <class CharT, class Traits>
inline basic_ostream<CharT, Traits> &operator<<(basic_ostream<CharT, Traits> &os,
		const thread::id &id) {
	return os << id.value();
}

namespace this_thread {
inline thread::id get_id() noexcept { return thread::id(ps3_thr::current_id()); }
inline void yield() noexcept { ps3_thr::yield_now(); }
template <class Rep, class Period>
void sleep_for(const chrono::duration<Rep, Period> &d) {
	long long us = chrono::duration_cast<chrono::microseconds>(d).count();
	if (us <= 0) { ps3_thr::yield_now(); return; }
	ps3_thr::sleep_us(us);
}
template <class Clock, class Dur>
void sleep_until(const chrono::time_point<Clock, Dur> &tp) { sleep_for(tp - Clock::now()); }
} // namespace this_thread

} // namespace std

#endif // __cplusplus
#endif // PS3_STD_THREADS_H