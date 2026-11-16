#include "BarrierCallback.h"

typedef struct {
	TYPE group;
	VTYPE * head; 
	CBDECL();
} Barrier;

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static Barrier b CALIGN;
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL block( &b );

static inline bool block( Barrier * b ) {
	CBSTART();											// must be first
	
	VTYPE ord CALIGN = 0;								// must be initialized as race
	VTYPE * prev CALIGN = Fas( b->head, &ord );			// atomic instruction

	if ( LIKELY( prev != NULL ) ) {						// followers
		await( *prev != 0 );							// wait for list position
		ord = 1 + *prev;								// count arrivals
	} else {
		ord = 1;										// leader
	} // if

	if ( LIKELY( ord < b->group ) ) {					// followers
		await( ord == 0 );								// wait for quorum
	} else {
		b->head = NULL;									// leader
	} // if
	CBEND();											// must appear in safe location
	if ( LIKELY( prev != NULL ) ) *prev = 0;			// skip list end
	return ord != 0;
} // block

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b = (Barrier){ .group = N, .head = NULL CBINIT() };
} // ctor

void __attribute__((noinline)) dtor() {
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "gcc -Wall -Wextra -std=gnu11 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierStack Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
