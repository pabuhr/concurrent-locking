#include "BarrierCallback.h"

#include <mutex>

CB( void callback( void ) {} )							// closure for callback before triggering barrier

struct Barrier {
	struct WaitElement {								// POD
		WaitElement * volatile Next; 
	}; 

	static inline WaitElement * FIRED = (WaitElement *)1;

	TYPE group, count; 
	std::mutex Lock; 
	WaitElement * WaitChain; 
	CBDECL();											// declares callback

	bool arrive_and_wait() { 
		CBSTART();										// must be first

		WaitElement E = { nullptr }; 
		E.Next = nullptr;
		Lock.lock(); 
		decltype( WaitChain ) ch = WaitChain; 
		count += 1; 
		if ( count == group ) { 
			// We are leader of our specific platoon -- we are last to arrive and completed the platoon
			// by holding the lock we obstruct all subsequent arrivals and generations
			// All threads in future generations are or will be blocked by the lock
			// We can safely run completion Callback here if desired -- we enjoy mutual exclusion BVO Lock
			// Other threads that arrived subsequently will wait on Lock
			CBEND();									// must appear in safe location
			count = 0; 
			WaitChain = nullptr; 
			Lock.unlock(); 

			// We have detached the chain 
			// All the elements belong to this generation
			// Wake all the elements on the chain in turn 
			while ( ch != nullptr ) {
				auto cur = ch ; 
				ch = ch->Next;
				cur->Next = FIRED;
//				ch = Fas( ch->Next, FIRED ); 
			}
			return true;        
		}
    
		// We are follower
		// Push ourselves on to the WaitChain 
		E.Next = ch; 
		WaitChain = &E; 
		Lock.unlock(); 

		Fence();
		await( E.Next == FIRED );						// wait for my generation 
		return false;       
	} 
};

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static Barrier b CALIGN;
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL b.arrive_and_wait()

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b.group = N;
	b.count = 0;
	lockSize = sizeof( Barrier );
} // ctor

void __attribute__((noinline)) dtor() {
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "g++ -Wall -Wextra -Werror -Wno-volatile -std=c++20 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierC++Mutex Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
