#include "BarrierCallback.h"

#include <mutex>

CB( void callback( void ) {} )							// closure for callback before triggering barrier

struct BarrierLockCPS {
	struct WaitElement {
		std::atomic<WaitElement *> Next {nullptr}; 
	}; 

	static inline std::atomic<WaitElement *> const FIRED = (WaitElement *) uintptr_t(1); 

	const TYPE GroupSize; 
	std::mutex Lock {}; 
	TYPE Count {}; 
	WaitElement * WaitChain {}; 
	CBDECL();											// declares callback

	BarrierLockCPS() = delete; 
	explicit BarrierLockCPS (TYPE G CB(, CBTYPE callback )) : GroupSize(G) CB(, callback(callback)) { 
		assert (G >= 1); 
	} 

	bool arrive_and_wait() { 
		CBSTART();										// must be first

		WaitElement E; 
		E.Next.store (nullptr, std::memory_order_relaxed); 
		auto gs = GroupSize; 
		Lock.lock(); 
		auto ch = WaitChain; 
		assert (ch != &E && ch != FIRED); 
		auto tally = ++Count; 
		assert (tally > 0 && tally <= gs); 
		if (tally == gs) { 
			Count = 0; 
			// We are leader of our specific platoon -- we are last to arrive and completed the platoon
			// by holding the lock we obstruct all subsequent arrivals and generations
			// All threads in future generations are or will be blocked by the lock
			// We can safely run completion Callback here if desired -- we enjoy mutual exclusion BVO Lock
			// Other threads that arrived subsequently will wait on Lock
			WaitChain = nullptr; 
			Lock.unlock(); 

			// We have detached the chain 
			// All the elements belong to this generation
			// Wake all the elements on the chain in turn 
			TYPE k = 0;                   // chain cardinality
			while (ch != nullptr) {
				++k; 
				ch = ch->Next.exchange(FIRED); 
			}
			assert (k == (gs-1)); 
			CBEND();									// must appear in safe location
			return true;        
		}
    
		// We are follower
		// Push ourselves on to the WaitChain 
		E.Next.store (ch); 
		WaitChain = &E; 
		Lock.unlock(); 

		// Wait turn of our generation 
		while (E.Next.load (std::memory_order_acquire) != FIRED) { 
			Pause(); 
		}
		return false;       
	} 
};

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static BarrierLockCPS b( N CB(, callback ) );
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL b.arrive_and_wait()

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	lockSize = sizeof( BarrierLockCPS );
} // ctor

void __attribute__((noinline)) dtor() {
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "g++ -Wall -Wextra -Werror -Wno-volatile -std=c++20 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierC++Mutex Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
