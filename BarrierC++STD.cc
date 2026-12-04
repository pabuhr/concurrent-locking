// Can have callback because supported of std::barrier but no distinguished-thread.

#include "BarrierCallback.h"

#include <barrier>

CB( void callback( void ) {} )							// closure for callback before triggering barrier

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static std::barrier b( 0 );								// factious initialization, use post declaration initialization
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL b.arrive_and_wait()

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b.~barrier();										// destroy prior initialization
	new( &b ) std::barrier{ (long int)N, CB(, callback ) }; // placement initialization of global
	lockSize = sizeof( std::barrier<> );
} // ctor

void __attribute__((noinline)) dtor() {
	// global declaration makes implicit destructor call
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "g++ -Wall -Wextra -Werror -Wno-volatile -std=c++20 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierC++STD Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
