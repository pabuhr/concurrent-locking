// The test harness creates N pthread worker-threads, and then blocks for a fixed period of time, T, after which a
// global stop-flag is set to indicate an experiment is over.  The N threads repeatedly attempt entry into a
// self-checking critical-section until the stop flag is set.  During the T seconds, each thread counts the number of
// times it enters the critical section. The higher the aggregate count, the better an algorithm, as it is able to
// process more requests for the critical section per unit time.  When the stop flag is set, a worker thread stops
// entering the critical section, and atomically adds it subtotal entry-counter to a global total entry-counter. When
// the driver unblocks after T seconds, it busy waits until all threads have noticed the stop flag and added their
// subtotal to the global counter, which is then stored.  Five identical experiments are performed, each lasting T
// seconds. The median value of the five results is printed.

#ifdef __cplusplus
#include <atomic>
#define _Atomic( T ) std::atomic<T>
#define TYPEOF( T ) decltype( +T )						// silly magic with the '+'
#else
#define _GNU_SOURCE										// See feature_test_macros(7)
#include <stdatomic.h>
#define TYPEOF( T ) typeof( T )
#endif // __cplusplus

#include <stdio.h>
#include <stddef.h>										// size_t, ssize_t
#include <stdlib.h>										// abort, exit, atoi, rand, qsort
#include <stdbool.h>									// true, false
#include <math.h>										// sqrt
#include <assert.h>
#include <pthread.h>
#include <errno.h>										// errno
#include <stdint.h>										// uintptr_t, UINTPTR_MAX
#include <sys/time.h>
#include <poll.h>										// poll
#include <malloc.h>										// memalign
#include <unistd.h>										// getpid
#include <string.h>										// strcmp
#include <limits.h>										// ULONG_MAX
#ifdef CFMT												// output comma format
#include <locale.h>
#endif // CFMT

#ifdef __ARM_ARCH
#define WO( stmt ) stmt
#else
#define WO( stmt ) do {} while (0)
#endif

#if __GNUC__ >= 7										// valid GNU compiler diagnostic ?
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"	// Mute g++
#endif // __GNUC__ >= 7

#define CACHE_ALIGN 64									// Intel recommendation
#define CALIGN __attribute__(( aligned(CACHE_ALIGN) ))

#define LIKELY(x)   __builtin_expect(!!(x), 1)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)

#ifdef FAST
	// unlikely
	#define FASTPATH(x) __builtin_expect(!!(x), 0)
	#define SLOWPATH(x) __builtin_expect(!!(x), 1)
#else
	// likely
	#define FASTPATH(x) __builtin_expect(!!(x), 1)
	#define SLOWPATH(x) __builtin_expect(!!(x), 0)
#endif // FASTPATH

#define MIN( x, y ) ((x < y) ? (x) : (y))
#define MAX( x, y ) ((x > y) ? (x) : (y))

#define xstr(s) str(s)
#define str(s) #s

//------------------------------------------------------------------------------

typedef size_t TYPE;									// unsigned addressable unsigned word-size
typedef ssize_t STYPE;									// signed addressable signed word-size
typedef volatile TYPE VTYPE;							// volatile addressable unsigned word-size
typedef volatile STYPE VSTYPE;							// volatile addressable signed word-size
typedef uint32_t RTYPE;									// unsigned 32-bit integer

typedef uint8_t BYTESIZE;
typedef volatile uint8_t VBYTESIZE;
#if __WORDSIZE == 64
typedef uint32_t HALFSIZE;
typedef volatile uint32_t VHALFSIZE;
typedef uint64_t WHOLESIZE;
typedef volatile uint64_t VWHOLESIZE;
#else
typedef uint16_t HALFSIZE;
typedef volatile uint16_t VHALFSIZE;
typedef uint32_t WHOLESIZE;
typedef volatile uint32_t VWHOLESIZE;
#endif // __WORDSIZE == 64

#ifdef ATOMIC
#define VTYPE _Atomic(TYPE)
#define VBYTESIZE _Atomic(BYTESIZE)
#define VHALFSIZE _Atomic(HALFSIZE)
#define VWHOLESIZE _Atomic(WHOLESIZE)
#endif // ATOMIC

//------------------------------------------------------------------------------

// Architectural ST-LD memory fences: In theory explicit memory fences should be obviated by the C11 automated atomic
// declarations, which is provided by specifying -DATOMIC.  Unfortunately, the current implementations of C11 atomic
// operators is still sub-optimal compared to hand fencing. Manually annotating every load/store with atomic macros is
// more error prone because there is more to get wrong than manually fencing.

#ifdef ATOMIC
	#if defined( LPAUSE ) || defined( MPAUSE )
		#error Compilation options LPAUSE/MPAUSE are incompatible with ATOMIC.
	#endif
	#define Fence() do {} while (0)
#else
	#if defined(__x86_64)
		//#define Fence() __asm__ __volatile__ ( "mfence" )
		#define Fence() __asm__ __volatile__ ( "lock; addq $0,128(%%rsp);" ::: "cc" )
	#elif defined(__i386)
		#define Fence() __asm__ __volatile__ ( "lock; addl $0,128(%%esp);" ::: "cc" )
	#elif defined(__ARM_ARCH)
		#define Fence() __asm__ __volatile__ ( "DMB ISH" ::: )
	#else
		#error unsupported architecture
	#endif
#endif // ATOMIC

// pause to prevent excess processor bus usage
#if defined( LPAUSE ) && defined( MPAUSE )
	#error Compilation options LPAUSE and MPAUSE cannot be used together.
#endif

#if defined( __i386 ) || defined( __x86_64 )

#if defined( LPAUSE )
	#define Pause() __asm__ __volatile__ ( "lfence" )
#elif defined( MPAUSE )
	// Do not use VTYPE because -DATOMIC changes it.
	inline TYPE MonitorLD( volatile TYPE * A ) {
		TYPE rv = 0;
		__asm__ __volatile__ (
			"xorq %%rcx,%%rcx; xorq %%rdx,%%rdx; monitorx; mov (%[RA]), %[RV];  "
			: [RV] "=r" (rv)
			: [RA] "a" (A)
			: "rcx", "rdx", "memory") ;
		return rv ;
	}
	inline void MWait( int timo __attribute__(( unused )) ) { // newer mwait takes an argument
		__asm__ __volatile__ ( "xorq %%rcx,%%rcx; xorq %%rax,%%rax; mwaitx; " ::: "rax", "rcx" );
	}
	#define MPause( E, C ) { while ( (TYPEOF(E))MonitorLD( (volatile TYPE *)(&(E)) ) C ) { MWait( 0 ); } }
	#define MPauseS( S, E, C ) { while ( ( S (TYPEOF(E))MonitorLD( (volatile TYPE *)(&(E)) ) ) C ) { MWait( 0 ); } }
	#define Pause() __asm__ __volatile__ ( "pause" ::: )
#else
	#define Pause() __asm__ __volatile__ ( "pause" ::: )
#endif // LPAUSE

#elif defined(__ARM_ARCH)

#if defined( LPAUSE )
	#define Pause() __asm__ __volatile__ ( "DMB ISH" ::: )
#elif defined( MPAUSE )
	inline TYPE MonitorLD( volatile TYPE * A ) {
		TYPE v = 0;
		// Polymorphic based on size of operand => automagically selects w or x register for %0.
		__asm__ __volatile__ ( "wfe; ldaxr %0,%1; " : "=r" (v) : "Q" (*A) );
		return v;
	} // MonitorLD

	#define sevl() __asm__ __volatile__ ( "sevl" )
	// Polymorphic on operand using type erasure => use uintptr_t so both values and pointers work.
	#define MPause( E, C ) { sevl(); while ( (TYPEOF(E))MonitorLD( (volatile TYPE *)(&(E)) ) C ) {} }
	#define MPauseS( S, E, C ) { sevl(); while ( ( S (TYPEOF(E))MonitorLD( (volatile TYPE *)(&(E)) ) ) C ) {} }
	#define Pause() __asm__ __volatile__ ( "YIELD" ::: )
#else
	#define Pause() __asm__ __volatile__ ( "ISB SY" ::: )
#endif // LPAUSE

#else
	#error unsupported architecture
#endif

//------------------------------------------------------------------------------

// Treat lock/change parameter as reference.
#define Ldm( lock, memorder ) __atomic_load_n( (&(lock)), memorder )
#define Ld( lock ) Ldm( lock, __ATOMIC_ACQUIRE )
#define Strm( lock, value, memorder ) __atomic_store_n( (&(lock)), value, memorder )
#define Str( lock, value ) Strm( lock, value, __ATOMIC_RELEASE ) 
#define Clrm( lock, memorder ) __atomic_clear( (&(lock)), memorder )
#define Clr( lock ) Clrm( lock, __ATOMIC_RELEASE )
#define Tasm( lock, memorder ) __atomic_test_and_set( (&(lock)), memorder )
#define Tas( lock ) Tasm( lock, __ATOMIC_ACQUIRE )
#define Casm( change, comp, assn, smemorder, fmemorder ) ({TYPEOF(comp) __temp = (comp); __atomic_compare_exchange_n( (&(change)), (&(__temp)), (assn), false, smemorder, fmemorder ); })
#define Cas( change, comp, assn ) Casm( change, comp, assn, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST )
#define Caswm( change, comp, assn, smemorder, fmemorder ) ({TYPEOF(comp) __temp = (comp); __atomic_compare_exchange_n( (&(change)), (&(__temp)), (assn), true, smemorder, fmemorder ); })
#define Casw( change, comp, assn ) Caswm( change, comp, assn, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST )
#define Casvm( change, comp, assn, smemorder, fmemorder ) __atomic_compare_exchange_n( (&(change)), (&(comp)), (assn), false, smemorder, fmemorder )
#define Casv( change, comp, assn ) Casvm( change, comp, assn, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST )
#define Casvwm( change, comp, assn, smemorder, fmemorder ) __atomic_compare_exchange_n( (&(change)), (&(comp)), (assn), true, smemorder, fmemorder )
#define Casvw( change, comp, assn ) Casvwm( change, comp, assn, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST )
#define Fasm( change, assn, memorder ) __atomic_exchange_n( (&(change)), (assn), memorder )
#define Fas( change, assn ) Fasm( change, assn, __ATOMIC_SEQ_CST )
#define Faim( change, Inc, memorder ) __atomic_fetch_add( (&(change)), (Inc), memorder )
#ifndef __cplusplus
#define Fai( change, Inc ) Faim( change, Inc, __ATOMIC_SEQ_CST )
#else
#define Fai( change, Inc ) change.fetch_add( Inc )
#endif // __cplusplus

#define await( E ) while ( ! (E) ) Pause()
//#define await( E ) while ( ! (E) ) sched_yield()

//------------------------------------------------------------------------------

static inline TYPE rdtsc( void ) {						// read processor's time-stamp counter
	#if defined( __x86_64__ )
	TYPE rax, rdx, ecx;
	__asm__ __volatile__ ( "rdtscp; " : "=a" (rax), "=d" (rdx), "=c" (ecx) :: );
	return (rdx << 32) + rax;
	#elif defined( __i386__ )
	TYPE count;
	asm volatile ( "rdtsc" : "=A" (count) );
	#elif defined( __aarch64__ ) || defined( __arm__ )
	// https://github.com/google/benchmark/blob/v1.1.0/src/cycleclock.h#L116
	TYPE count;
	asm volatile ( "mrs %0, cntvct_el0" : "=r" (count) );
	return count;
	#else
		#error unsupported architecture
	#endif
} // rdtsc

// Marsaglia shift-XOR PRNG with thread-local state
// Period is 4G-1
// 0 is absorbing and must be avoided
// Low-order bits are not particularly random
// Self-seeding based on address of thread-local state
// Not reproducible run-to-run because of user-mode address space randomization
// Pipelined to allow OoO overlap with reduced dependencies
// Critically, return the current value, and compute and store the next value
// Optionally, sequester R on its own cache line to avoid false sharing
// but on linux __thread "initial-exec" TLS variables are already segregated.

static __thread RTYPE RandomState;
static __attribute__(( unused, noinline )) RTYPE PRNG() { // must be called
	uint32_t ret = RandomState;
	RandomState ^= RandomState << 6;
	RandomState ^= RandomState >> 21;
	RandomState ^= RandomState << 7;
	return ret;
} // PRNG

//------------------------------------------------------------------------------

static __attribute__(( unused )) inline TYPE cycleUp( TYPE v, TYPE n ) { return ( ((v) >= (n - 1)) ? 0 : (v + 1) ); }
static __attribute__(( unused )) inline TYPE cycleDown( TYPE v, TYPE n ) { return ( ((v) <= 0) ? (n - 1) : (v - 1) ); }

#if defined( __GNUC__ )									// GNU gcc compiler ?
// O(1) polymorphic integer log2, using clz, which returns the number of leading 0-bits, starting at the most
// significant bit (single instruction on x86)
#define Log2( n ) ( sizeof(n) * __CHAR_BIT__ - 1 - (			\
				  ( sizeof(n) ==  4 ) ? __builtin_clz( n ) :	\
				  ( sizeof(n) ==  8 ) ? __builtin_clzl( n ) :	\
				  ( sizeof(n) == 16 ) ? __builtin_clzll( n ) :	\
				  -1 ) )
#else
static __attribute__(( unused )) int Log2( int n ) {	// fallback integer log2( n )
	return n > 1 ? 1 + Log2( n / 2 ) : n == 1 ? 0 : -1;
}
#endif // __GNUC__

static __attribute__(( unused )) inline int Clog2( int n ) { // integer ceil( log2( n ) )
	if ( n <= 0 ) { fprintf( stderr, "***ERROR*** Clog2 argument <= 0\n" ); abort(); }
	int ln = Log2( n );
	return ln + ( (n - (1 << ln)) != 0 );				// check for any 1 bits to the right of the most significant bit
}

//------------------------------------------------------------------------------

#ifdef CNT
struct CALIGN cnts {
	uint64_t cnts[CNT + 1];
};
static struct cnts ** counters CALIGN;
#endif // CNT

//------------------------------------------------------------------------------

// Do not use VTYPE because -DATOMIC changes it.
static _Atomic(TYPE) stop CALIGN = false;
static _Atomic(TYPE) Arrived CALIGN = 0;
static uintptr_t N CALIGN, Threads CALIGN, Time CALIGN;
static intptr_t Degree CALIGN = -1;
static size_t lockSize = 0;


//------------------------------------------------------------------------------

// memory allocator to align or not align storage
#define Allocator( size ) memalign( CACHE_ALIGN, ((size) + CACHE_ALIGN - 1) ) /* protect allocation end from next allocation */

//------------------------------------------------------------------------------

#ifdef FAST
enum { MaxStartPoints = 64 };
static unsigned int NoStartPoints CALIGN;
static uint64_t * Startpoints CALIGN;

// To ensure the single thread exercises all aspects of an algorithm, it is assigned different start-points on each
// access to the critical section by randomly changing its thread id.  The randomness is accomplished using
// approximately 64 pseudo-random thread-ids, where 64 is divided by N to get R repetitions, e.g., for N = 5, R = 64 / 5
// = 12.  Each of the 12 repetition is filled with 5 random value in the range, 0..N-1, without replacement, e.g., 0 3 4
// 1 2.  There are no consecutive thread-ids within a repetition but there may be between repetition.  The thread cycles
// through this array of ids during an experiment.

static inline unsigned int startpoint( unsigned int pos ) {
	assert( pos < NoStartPoints );
	return Startpoints[pos];
//	return rand() % N;
} // startpoint
#endif // FAST

//------------------------------------------------------------------------------

#ifndef NCS_DELAY
#define NCS_DELAY 0
#endif // NCS_DELAY

#ifndef CS_DELAY
#define CS_DELAY 20
#endif // CS_DELAY

enum {
	NCSTimes = NCS_DELAY,								// time delay before attempting entry to CS
	CSTimes  = CS_DELAY,								// time spent in CS + random-number call
};

static TYPE HPAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static volatile RTYPE randomChecksum CALIGN = 0;
static volatile RTYPE sumOfThreadChecksums CALIGN = 0;
// Do not use VTYPE because -DATOMIC changes it.
static volatile TYPE CurrTid CALIGN = 0;				// shared, current thread id in critical section
static TYPE HPAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#if NCS_DELAY != 0
	#define NCS_DECL
	// #define NCS if ( UNLIKELY( id == 0 && N > 1 ) ) NonCriticalSection( id )
	#define NCS if ( UNLIKELY( N > 1 ) ) NonCriticalSection()
	static inline void NonCriticalSection() {
		// volatile RTYPE randomNumber = PRNG() % NCSTimes; // match with CS
		// for ( volatile TYPE delay = 0; delay < randomNumber; delay += 1 ) {} // short random delay
		#ifdef RANDOM
		// TYPE times = PRNG() % NCSTimes;
		TYPE times = rdtsc() % NCSTimes;
		#else
		TYPE times = NCSTimes;
		#endif // RANDOM
		// Do not use VTYPE because -DATOMIC changes it.
		for ( volatile TYPE delay = 0; delay < times; delay += 1 ) {} // short fixed delay
	} // NonCriticalSection
#else
	#define NCS_DECL
	#define NCS
#endif // NCS_DELAY != 0

static int RUNS = 5;									// total experiment repetitions
static volatile int Run CALIGN = 0;						// current experiment repetition

#ifdef CONVOY
static TYPE convoy[16][128][128];						// [RUNS][THREADS][THREADS]
#endif // CONVOY

#if CS_DELAY != 0
__attribute__(( unused )) static inline RTYPE CS( const TYPE tid __attribute__(( unused )) ) { // parameter unused for CSTIME == 0
	#ifdef CONVOY
	convoy[Run][tid][CurrTid] += 1;						// can be off by 1 for thread 0
	#endif // CONVOY

	CurrTid = tid;										// CurrTid is global

	// If the critical section is violated, the additions are corrupted because of the load/store race unless there is
	// perfect interleaving. Note, the load, delay, store to increase the chance of detecting a violation.
	RTYPE randomNumber = PRNG();						// belt and
	volatile RTYPE copy = randomChecksum;
	#ifdef RANDOM
	// TYPE times = PRNG() % NCSTimes;
	TYPE times = rdtsc() % NCSTimes;
	#else
	TYPE times = CSTimes;
	#endif // RANDOM
	// Do not use VTYPE because -DATOMIC changes it.
	for ( volatile TYPE delay = 0; delay < times; delay += 1 ) {} // short delay
	randomChecksum = copy + randomNumber;

	// The assignment to CurrTid above can delay in a store buffer, that is, committed but not pushed into coherent
	// space. Hence, the load below fetchs the value from the store buffer via look aside instead of the coherent
	// version.  If this scenario occurs for multiple threads in the CS, these threads do not detect the violation
	// because their copy of CurrTid in the store buffer is unchanged.
	if ( CurrTid != tid ) {								// suspenders
		printf( "Interference Id:%zu\n", tid );
		abort();
	} // if

	return randomNumber;
} // CS
#else
static inline RTYPE CS( const TYPE tid __attribute__(( unused )) ) { // parameter unused for CSTIME == 0
	#ifdef CONVOY
	convoy[Run][tid][CurrTid] += 1;						// can be off by 1 for thread 0
	#endif // CONVOY

	CurrTid = tid;										// CurrTid is global
	return 0;
} // CS
#endif // CS_DELAY != 0

//------------------------------------------------------------------------------

#if defined( FAST ) || defined( NCS_DELAY )
void randPoints( uint64_t points[], unsigned int numPoints, unsigned int N ) {
	//printf( "randPoints points %p, numPoints %d, N %d\n", points, numPoints, N );
	points[0] = N;
	for ( unsigned int i = 0; i < numPoints; i += N ) {
		for ( unsigned int j = i; j < i + N; j += 1 ) {
			unsigned int v;
		  L: v = rand() % N;
			size_t k;
			for ( k = i; k < j; k += 1 ) {
				if ( points[k] == v ) goto L;
			} // for
			// Unknown performance drop caused by following assert, use -DNDEBUG for experiments
			assert( k < numPoints );
			points[k] = v;
		} // for
	} // for
#if 0
	printf( "\nN %d numPoints %d\n", N, numPoints );
	for ( size_t i = 0; i < numPoints; i += 1 ) {
		printf( "%2jd ", points[i] );
		if ( (i+1) % N == 0 ) printf( "\n" );
	} // for
	printf( "\n" );
#endif // 0
} // randPoints
#endif // FAST || NCS_DELAY

//------------------------------------------------------------------------------

// Vary concurrency level to help detect exclusion failure and progress-liveness bugs in lock algorithms and
// implementations.  In many cases lock bugs do not ever manifest in steady-state, so varying the concurrency level
// randomly every 10 msecs is usually able to perturb the system to "shake out" more lock bugs.
//
// All threads are explicitly and intentionally quiesced while changing concurrency levels to increase the frequency at
// which the lock shifts between contended and uncontended states.  Specifically, concurrency shifts from M to 0 to N
// instead of from M to N.
//
// We expect "Threads" to remain stable - Should be a stationary field.  When the barrier is operating BVO VStress != 0,
// Threads serves as a bound on concurrency.  The actual concurrency level at any given time will be in [1,Threads].
// Arrive() respects the Halt flag.

#ifdef STRESSINTERVAL
static int StressInterval CALIGN = STRESSINTERVAL;		// 500 is good
static volatile int BarHalt CALIGN = 0;

static int __attribute__((noinline)) PollBarrier() {
  if ( BarHalt == 0 ) return 0;
	// singleton barrier instance state
	static volatile int Ticket = 0;
	static volatile int Grant  = 0;
	static volatile int Gate   = 0;
	static volatile int nrun   = 0;
	static const int Verbose   = 1;

	static int ConcurrencyLevel = 0;

	// We have distinct non-overlapping arrival and draining/departure phases
	// Lead threads waits inside CS for quorum
	// Follower threads wait at entry to CS on ticket lock
	// XXX ASSERT (Threads > 0);
	int t = Fai(&Ticket, 1);
	while ( Grant != t ) Pause();

	if ( Gate == 0 ) {
		// Wait for full quorum
		while ( (Ticket - t) != Threads ) Pause();
		// Compute new/next concurrency level - cohort
		// Consider biasing PRNG to favor 1 to more frequently alternate contended
		// and uncontended modes.
		// Release a subset of the captured threads
		// We expect the formation of the subsets to be effectively random,
		// but if that's not the case we can use per-thread flags and explicitly
		// select a random subset for the next epoch.
		if ( (rand() % 10) == 0 ) {
			Gate = 1;
		} else {
			Gate = (rand() % Threads) + 1;
		}
		ConcurrencyLevel = Gate;
		if ( Verbose ) printf ("L%d", Gate);
		// XXX ASSERT (Gate > 0);
		// XXX ASSERT (BarHalt != 0);
		BarHalt = 0;
		nrun = 0;
	} // if

	// Consider : shift Verbose printing to after incrementing Grant
	if ( Verbose ) {
		int k = Fai( nrun, 1 );
		if ( k == (ConcurrencyLevel-1) ) printf( "; " );
		if ( k >= ConcurrencyLevel ) printf( "?" );
	} // if

	Gate -= 1;
	// Need ST-ST barrier here
	// Release ticket lock
	Grant += 1;

	// Consider a randomized delay here ...
	return 0;
} // PollBarrier
#endif // STRESSINTERVAL

//------------------------------------------------------------------------------

#if defined( __linux ) && defined( PIN )
void setCPUmask( pthread_t pthreadid, int cpu ) {		// -1 => turn off affinity
	cpu_set_t mask;
	CPU_ZERO( &mask );

	if ( cpu >= 0 ) { CPU_SET( cpu, &mask ); }
	else { memset( &mask, '\xff', sizeof(cpu_set_t) ); } // must turn on all bits to reset

	int rc = pthread_setaffinity_np( pthreadid, sizeof(cpu_set_t), &mask );
	if ( rc != 0 ) {
		errno = rc;
		char buf[64];
		snprintf( buf, 64, "***ERROR*** setaffinity failure for CPU %d", cpu );
		perror( buf );
		abort();
	} // if
} // setCPUmask

size_t affinity( pthread_t pthreadid, unsigned int tid ) {
// There are many ways to assign threads to processors: cores, chips, etc.
// On the AMD, we find starting at core 32 and sequential assignment is sufficient.
// Below are alternative approaches.

#if 1
#if defined( nasus )
	#if ! defined( HYPERAFF ) && ! defined( LINEARAFF )		// default affinity
	#define HYPERAFF
	#endif // HYPERAFF

	enum { OFFSETSOCK = 1 /* 0 origin */, SOCKETS = 2, CORES = 64, HYPER = 1 };
	#if defined( LINEARAFF )
	int cpu = tid + ((tid < CORES) ? OFFSETSOCK * CORES : HYPER < 2 ? OFFSETSOCK * CORES : CORES * SOCKETS);
	#endif // LINEARAFF
	#if defined( HYPERAFF )
	int cpu = OFFSETSOCK * CORES + (tid / 2) + ((tid % 2 == 0) ? 0 : CORES * SOCKETS);
	#endif // HYPERAFF
#elif defined( swift ) || defined( plg2 )
	#if ! defined( HYPERAFF ) && ! defined( LINEARAFF )	     // default affinity
	#define HYPERAFF
	#endif // HYPERAFF

	enum { OFFSETSOCK = 1 /* 0 origin */, SOCKETS = 2, CORES = 128, HYPER = 1 };
	#if defined( LINEARAFF )
	int cpu = tid + ((tid < CORES) ? OFFSETSOCK * CORES : HYPER < 2 ? OFFSETSOCK * CORES : CORES * SOCKETS);
	#endif // LINEARAFF
	#if defined( HYPERAFF )
	int cpu = OFFSETSOCK * CORES + (tid / 2) + ((tid % 2 == 0) ? 0 : CORES * SOCKETS);
	#endif // HYPERAFF
#elif defined( pyke )
	#if ! defined( HYPERAFF ) && ! defined( LINEARAFF )		// default affinity
	#define HYPERAFF
	#endif // HYPERAFF

	enum { OFFSETSOCK = 0 /* 0 origin */, SOCKETS = 2, CORES = 24, HYPER = 1 /* wrap on socket */ };
	#if defined( LINEARAFF )
	int cpu = tid + ((tid < CORES) ? OFFSETSOCK * CORES : HYPER < 2 ? OFFSETSOCK * CORES : CORES * SOCKETS);
	#endif // LINEARAFF
	#if defined( HYPERAFF )
	int cpu = OFFSETSOCK * CORES + (tid / 2) + ((tid % 2 == 0) ? 0 : CORES * SOCKETS );
	#endif // HYPERAFF
#elif defined( java )
	#if ! defined( HYPERAFF ) && ! defined( LINEARAFF )		// default affinity
	#define HYPERAFF
	#endif // HYPERAFF

	enum { OFFSETSOCK = 0 /* 0 origin */, SOCKETS = 2, CORES = 32, HYPER = 1 /* wrap on socket */ };
	#if defined( LINEARAFF )
	int cpu = tid + ((tid < CORES) ? OFFSETSOCK * CORES : HYPER < 2 ? OFFSETSOCK * CORES : CORES * SOCKETS);
	#endif // LINEARAFF
	#if defined( HYPERAFF )
	int cpu = OFFSETSOCK * CORES + (tid / 2) + ((tid % 2 == 0) ? 0 : CORES * SOCKETS );
	#endif // HYPERAFF
#else
#if defined( HYPERAFF )
	#error HYPERAFF unsupported for this architecture.
#endif // HYPERAFF
#define LINEARAFF
#if defined( algol )
	enum { OFFSETSOCK = 1 /* 0 origin */, SOCKETS = 2, CORES = 48, HYPER = 1 };
#elif defined( prolog )
	enum { OFFSETSOCK = 0 /* 0 origin */, SOCKETS = 2, CORES = 64, HYPER = 1 }; // pretend 2 sockets
#elif defined( jax )
	enum { OFFSETSOCK = 1 /* 0 origin */, SOCKETS = 4, CORES = 24, HYPER = 2 /* wrap on socket */ };
#elif defined( cfapi1 )
	enum { OFFSETSOCK = 0 /* 0 origin */, SOCKETS = 1, CORES = 4, HYPER = 1 };
#else // default
	enum { OFFSETSOCK = 0 /* 0 origin */, SOCKETS = 2, CORES = 16, HYPER = 1 };
#endif // HOSTS
	int cpu = tid + ((tid < CORES) ? OFFSETSOCK * CORES : HYPER < 2 ? OFFSETSOCK * CORES : CORES * SOCKETS);
#endif // 0
#endif // computer

#if 0
	// 4x8x2 : 4 sockets, 8 cores per socket, 2 hyperthreads per core
	int cpu = (tid & 0x30) | ((tid & 1) << 3) | ((tid & 0xE) >> 1) + 32;
#endif // 0
	//printf( "%d\n", cpu );

	setCPUmask( pthreadid, cpu );
	return cpu;
} // affinity
#endif // linux && PIN

//------------------------------------------------------------------------------

static uint64_t ** entries CALIGN;						// holds CS entry results for each threads for all runs

#ifdef __cplusplus
#include xstr(Algorithm.cc)								// include algorithm for testing
#else
#include xstr(Algorithm.c)								// include algorithm for testing
#endif // __cplusplus

//------------------------------------------------------------------------------

static __attribute__(( unused )) void shuffle( unsigned int set[], const int size ) {
	unsigned int p1, p2, temp;

	for ( size_t i = 0; i < 200; i += 1 ) {				// shuffle array S times
		p1 = rand() % size;
		p2 = rand() % size;
		temp = set[p1];
		set[p1] = set[p2];
		set[p2] = temp;
	} // for
} // shuffle

//------------------------------------------------------------------------------

#define median(a) ((RUNS & 1) == 0 ? (a[RUNS/2-1] + a[RUNS/2]) / 2 : a[RUNS/2] )
static int compare( const void * p1, const void * p2 ) {
	size_t i = *((size_t *)p1);
	size_t j = *((size_t *)p2);
	return i > j ? 1 : i < j ? -1 : 0;
} // compare

//------------------------------------------------------------------------------

static void statistics( size_t N, uint64_t values[/* C++ does handle N */], double * avg, double * std, double * rstd ) {
	double sum = 0.;
	for ( size_t r = 0; r < N; r += 1 ) {
		sum += values[r];
	} // for
	*avg = sum / N;										// average
	sum = 0.;
	for ( size_t r = 0; r < N; r += 1 ) {				// sum squared differences from average
		double diff = values[r] - *avg;
		sum += diff * diff;
	} // for
	*std = sqrt( sum / N );
	*rstd = *avg == 0.0 ? 0.0 : *std / *avg * 100;
} // statisitics

//------------------------------------------------------------------------------

int main( int argc, char * argv[] ) {
	N = 8;												// defaults
	Time = 10;											// seconds

	switch ( argc ) {
	  case 5:
		if ( strcmp( argv[4], "d" ) != 0 ) {			// default ?
			Degree = atoi( argv[4] );					// Zhang d-ary
			if ( Degree < 2 ) goto USAGE;
		} // if
	  case 4:
		if ( strcmp( argv[3], "d" ) != 0 ) {			// default ?
			RUNS = atoi( argv[3] );						// experiment repetitions
			if ( RUNS < 1 || (RUNS & 1) == 0 ) goto USAGE;
		} // if
	  case 3:
		if ( strcmp( argv[2], "d" ) != 0 ) {			// default ?
			Time = atoi( argv[2] );						// experiment duration
			if ( (intptr_t)Time < 1 ) goto USAGE;
		} // if
	  case 2:
		if ( strcmp( argv[1], "d" ) != 0 ) {			// default ?
			N = atoi( argv[1] );						// number of threads
			if ( (intptr_t)N < 1 ) goto USAGE;
		} // if
		break;
	  USAGE:
	  default:
		printf( "Usage: %s [ threads (> 0) | 'd' (default) %jd [ duration (> 0, seconds) | 'd' (default) %jd "
				"[ repetitions (> 0 & odd) | 'd' (default) %d [ Zhang D-ary (> 1) | 'd' (default) %jd ] ] ] ]\n",
				argv[0], (intptr_t)N, (intptr_t)Time, RUNS, Degree == -1 ? 0 : Degree );
		exit( EXIT_FAILURE );
	} // switch

	#ifdef GROUP
	if ( N < GROUP ) {
		fprintf( stderr, "Error: T=%zd < G=%d\n", N, GROUP );
		exit( EXIT_FAILURE );
	} // if
	#endif // BARRIER

	RandomState = rdtsc();								// seed PRNG

	#ifdef CFMT
	#ifdef GROUP
	if ( N == GROUP ) {									// title
	#else
	if ( N == 1 ) {										// title
	#endif // BARRIER
		printf(
			"%s"
		#ifdef __cplusplus
			".cc"
		#else
			".c"
		#endif // __cplusplus
			, xstr(Algorithm)
		);
	} // if
	#endif // CFMT

	ctor();												// global algorithm constructor (may print)

	#ifdef CFMT
	#define QUOTE "'16"
	setlocale( LC_NUMERIC, "en_US.UTF-8" );

	#ifdef GROUP
	if ( N < GROUP ) {
		fprintf( stderr, "Error: T=%zd < G=%d\n", N, GROUP );
		exit( EXIT_FAILURE );
	} // if
	if ( N == GROUP ) {									// title
	#else
	if ( N == 1 ) {										// title
	#endif // GROUP
		printf(
			","
			#if defined( LINEARAFF )
			" LINEAR AFFINITY,"
			#endif // LINEARAFF
			#if defined( HYPERAFF )
			" HYPER AFFINITY,"
			#endif // HYPERAFF
			#ifdef FAST
			" FAST,"
			#endif // FAST
			#ifdef ATOMIC
			" ATOMIC,"
			#endif // ATOMIC
			#ifdef ATOMICINST
			" " xstr(ATOMICINST) ","
			#endif // ATOMICINST
			#ifdef THREADLOCAL
			" THREADLOCAL,"
			#endif // THREADLOCAL
			#if defined( NOEXPBACK ) && ! defined( MPAUSE )
			" NOEXPBACK,"
			#endif // NOEXPBACK
			#ifdef LPAUSE
			" LFENCE pause,"
			#endif // LPAUSE
			#ifdef MPAUSE
			" MONITOR pause,"
			#endif // MPAUSE
			#ifdef FCFS
			" %s,"
			#endif // FCFS
			#ifdef FCFSTest
			" FCFSTest,"
			#endif // FCFSTest
			" %d NCS spins,"
			#ifdef RANDOM
			" RANDOM,"
			#endif // RANDOM
			#ifndef BARRIER
			" %d CS spins,"
			#endif // ! BARRIER
			" %d runs median,"
			" %d-byte cache alignment",
			#ifdef FCFS
			xstr(FCFS),
			#endif // FCFS
			NCSTimes,
			#ifndef BARRIER
			CSTimes,
			#endif // ! BARRIER
			RUNS,
			CACHE_ALIGN
		);
		if ( Degree != -1 ) printf( " %jd-ary", Degree ); // Zhang only
		#ifndef BARRIER
		printf(
			"\n  N   T    CS Entries           AVG           STD   RSTD"
			#ifdef CNT
			"   CAVG"
			#endif // CNT
		#else
		#ifdef CALLBACK
		if ( N == BARRIER ) {
			CB( printf( ", CALLBACK" ); )
			CBCHK( printf( ", CALLBACK CHECK" ); )
		} // if
		#endif // CFMT
		printf(
			"\nThreads  Time  Barrier Entries    Time per (ns)"
		#endif // ! BARRIER
		);
		if ( lockSize != 0 ) printf( "  Lock Size" );
		printf( "\n" );
	} // if
	#else
	#define QUOTE "12"
	#endif // CFMT

	#ifdef GROUP
	printf( "%3u ", GROUP );
	#endif // BARRIER
	printf( "%7ju %5jd ", N, Time );

	#ifdef FAST
	assert( N <= MaxStartPoints );
	Threads = 1;										// fast test, Threads=1, N=1..32
	NoStartPoints = MaxStartPoints / N * N;				// floor( MaxStartPoints / N )
	Startpoints = Allocator( sizeof(TYPEOF(Startpoints[0])) * NoStartPoints );
	randPoints( Startpoints, NoStartPoints, N );
	#else
	Threads = N;										// allow testing of T < N
	#endif // FAST

	entries = (TYPEOF(entries[0]) *)malloc( sizeof(TYPEOF(entries[0])) * RUNS );
	#ifdef CNT
	counters = (TYPEOF(counters[0]) *)malloc( sizeof(TYPEOF(counters[0])) * RUNS );
	#endif // CNT
	for ( TYPEOF(RUNS) r = 0; r < RUNS; r += 1 ) {
		entries[r] = (TYPEOF(entries[0][0]) *)Allocator( sizeof(TYPEOF(entries[0][0])) * Threads );
#ifdef CNT
#ifdef FAST
		counters[r] = (TYPEOF(counters[0][0]) *)Allocator( sizeof(TYPEOF(counters[0][0])) * N );
#else
		counters[r] = (TYPEOF(counters[0][0]) *)Allocator( sizeof(TYPEOF(counters[0][0])) * Threads );
#endif // FAST
#endif // CNT
	} // for

#ifdef CNT
//#ifdef FAST
	// For FAST experiments, there is only thread but it changes its thread id to visit all the start points. Therefore,
	// all the counters for each id must be initialized and summed at the end.
	for ( TYPEOF(RUNS) r = 0; r < RUNS; r += 1 ) {
		for ( size_t id = 0; id < N; id += 1 ) {
			for ( size_t i = 0; i < CNT + 1; i += 1 ) { // reset for each run
				counters[r][id].cnts[i] = 0;
			} // for
		} // for
	} // for
//#endif // FAST
#endif // CNT

	#if defined( CONVOY )
	assert( RUNS <= 16 && N <= 128 );
	for ( size_t r = 0; r < RUNS; r += 1 ) {
		for ( size_t tid1 = 0; tid1 < N; tid1 += 1 ) {
			for ( size_t tid2 = 0; tid2 < N; tid2 += 1 ) {
				convoy[r][tid1][tid2] = 0;
			} // for
		} // for
	} // for
	#endif // CONVOY

	unsigned int set[Threads];
	for ( size_t i = 0; i < Threads; i += 1 ) set[ i ] = i;
	// srand( getpid() );
	// shuffle( set, Threads );							// randomize thread ids
	#ifdef STATS
	fprintf( stderr, "\nthread set: " );
	for ( size_t i = 0; i < Threads; i += 1 ) fprintf( stderr, "%u ", set[ i ] );
	fprintf( stderr, "\n" );
	#endif // STATS

	pthread_t workers[Threads];

	#ifdef PIN
	affinity( pthread_self(), 0 );						// temporary pin to target CPU
	#endif // PIN
	for ( size_t tid = 0; tid < Threads; tid += 1 ) {	// start workers
		int rc = pthread_create( &workers[tid], NULL, Worker, (void *)(size_t)set[tid] );
		if ( rc != 0 ) {
			errno = rc;
			perror( "***ERROR*** pthread create" );
			abort();
		} // if
		#ifdef PIN
		affinity( workers[tid], tid );
		#endif // PIN
	} // for
	#ifdef PIN
	setCPUmask( pthread_self(), -1 );					// unpin
	#endif // PIN

	for ( ; Run < RUNS;  ) {							// global variable
		// threads start first experiment immediately
		sleep( Time );									// delay for experiment duration
		stop = true;									// stop threads (atomic)

		while ( Arrived != Threads ) Pause();			// all threads stopped ?

		if ( randomChecksum != sumOfThreadChecksums ) {
			printf( "Interference run %d randomChecksum %u sumOfThreadChecksums %u\n", Run, randomChecksum, sumOfThreadChecksums );
			abort();
		} // if
		randomChecksum = sumOfThreadChecksums = 0;
		CurrTid = ULONG_MAX;							// reset for next run

		Run += 1;

		stop = false;									// start threads (atomic)
		while ( Arrived != 0 ) Pause();					// all threads started ?
	} // for

	for ( size_t tid = 0; tid < Threads; tid += 1 ) {	// terminate workers
		int rc = pthread_join( workers[tid], NULL );
		if ( rc != 0 ) {
			errno = rc;
			perror( "***ERROR*** pthread join" );
			abort();
		} // if
	} // for

	dtor();												// global algorithm destructor

	double avg = 0.0, std = 0.0, rstd;

	#ifdef STATS
	fprintf( stderr, "\nthreads:\n" );
	#endif // STATS
	for ( TYPEOF(RUNS) r = 0; r < RUNS; r += 1 ) {
		#ifdef STATS
		for ( size_t tid = 0; tid < Threads; tid += 1 ) {
			fprintf( stderr, "%" QUOTE "ju ", entries[r][tid] );
		} // for
		#endif // STATS
		statistics( Threads, entries[r], &avg, &std, &rstd );
		#ifdef STATS
		fprintf( stderr, ": avg %'1.f  std %'1.f  rstd %'2.f%%\n", avg, std, rstd );
		#endif // STATS
	} // for

	uint64_t totalCols[RUNS];

	#ifdef STATS
	fprintf( stderr, "\nruns:\n" );
	for ( size_t tid = 0; tid < Threads; tid += 1 ) {
		for ( TYPEOF(RUNS) r = 0; r < RUNS; r += 1 ) {
			totalCols[r] = entries[r][tid];				// must copy, row major order
			fprintf( stderr, "%" QUOTE "ju ", entries[r][tid] );
		} // for
		statistics( RUNS, totalCols, &avg, &std, &rstd );
		fprintf( stderr, ": avg %'1.f  std %'1.f  rstd %'2.f%%\n", avg, std, rstd );
	} // for
	#endif // STATS

	uint64_t sort[RUNS];

	for ( TYPEOF(RUNS) r = 0; r < RUNS; r += 1 ) {
		totalCols[r] = 0;
		for ( size_t tid = 0; tid < Threads; tid += 1 ) {
			totalCols[r] += entries[r][tid];
		} // for
		sort[r] = totalCols[r];
	} // for
	statistics( RUNS, totalCols, &avg, &std, &rstd );
	const double percent = 10.0;
	if ( rstd > percent ) printf( "Warning relative standard deviation %.1f%% greater than %.0f%% over %d runs.\n", rstd, percent, RUNS );

	qsort( sort, RUNS, sizeof(TYPEOF(sort[0])), compare );
	uint64_t med = median( sort );
	TYPEOF(RUNS) posn;									// run with median result
	for ( posn = 0; posn < RUNS && totalCols[posn] != med; posn += 1 ); // assumes RUNS is odd

	#ifdef STATS
	fprintf( stderr, "\ntotals: " );
	for ( TYPEOF(RUNS) i = 0; i < RUNS; i += 1 ) {		// print values
		fprintf( stderr, "%" QUOTE "ju ", totalCols[i] );
	} // for
	fprintf( stderr, "\nsorted: " );
	for ( TYPEOF(RUNS) i = 0; i < RUNS; i += 1 ) {		// print values
		fprintf( stderr, "%" QUOTE "jd ", sort[i] );
	} // for
	fprintf( stderr, "\nmedian posn:%d\n\n", posn );
	#endif // STATS

	printf( "%" QUOTE "ju %" QUOTE ".0f", med, (1.0 / (med / Time)) * 1000000000. ); // median round
	if ( lockSize != 0 ) printf( "   %8zd", lockSize );
	#ifndef BARRIER
	statistics( Threads, entries[posn], &avg, &std, &rstd ); // median thread
	printf( " %" QUOTE ".1f %" QUOTE ".1f %5.1f%%", avg, std, rstd );
	#endif // BARRIER

	#ifdef CNT
	// posn is the run containing the median result. Other runs are ignored.
	uint64_t cntsum;
	for ( size_t i = 0; i < CNT + 1; i += 1 ) {
		cntsum = 0;
		#ifdef FAST
		for ( size_t tid = 0; tid < N; tid += 1 ) {
		#else
		for ( size_t tid = 0; tid < Threads; tid += 1 ) {
		#endif // FAST
			cntsum += counters[posn][tid].cnts[i];
		} // for
		printf( " %5.1f%%", (double)cntsum / (double)totalCols[posn] * 100.0 );
	} // for
	#endif // CNT

	#ifdef CONVOY
	printf( "\n\n" );
	for ( size_t r = 0; r < RUNS; r += 1 ) {
		for ( size_t tid1 = 0; tid1 < N; tid1 += 1 ) {
			for ( size_t tid2 = 0; tid2 < N; tid2 += 1 ) {
				#ifdef CFMT
				printf( "%" QUOTE "ju ", convoy[r][tid1][tid2] ); // posn for median
				#else
				printf( "%16ju ", convoy[r][tid1][tid2] ); // posn for median
				#endif // CFMT
			} // for
			printf( "\n" );
		} // for
		printf( "\n" );
	} // for
	#endif // CONVOY

	for ( int r = 0; r < RUNS; r += 1 ) {
		free( entries[r] );
		#ifdef CNT
		free( counters[r] );
		#endif // CNT
	} // for
	#ifdef CNT
	free( counters );
	#endif // CNT

	free( entries );

	#ifdef FAST
	free( Startpoints );
	#endif // FAST

	printf( "\n" );
} // main

// Local Variables: //
// tab-width: 4 //
// compile-command: "gcc -Wall -std=gnu11 -O3 Harness.c -lpthread -lm" //
// End: //
