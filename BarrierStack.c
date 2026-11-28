#include "BarrierCallback.h"

typedef struct {
	VTYPE ord CALIGN;									// must be initialized as race
	VTYPE * prev CALIGN;								// atomic instruction
} Node;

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

	Node n CALIGN;
	n.ord = 0;											// must be initialized as race
	n.prev = Fas( b->head, &n.ord );					// atomic instruction

	if ( LIKELY( n.prev != NULL ) ) {					// followers
		await( *n.prev != 0 );							// wait for list position
		n.ord = 1 + *n.prev;							// count arrivals
	} else {
		n.ord = 1;										// leader
	} // if

	if ( LIKELY( n.ord < b->group ) ) {					// followers
		await( n.ord == 0 );							// wait for quorum
	} else {
		b->head = NULL;									// leader
	} // if
	CBEND();											// must appear in safe location
	if ( LIKELY( n.prev != NULL ) ) *n.prev = 0;		// skip list end
	return n.ord != 0;
} // block

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b = (Barrier){ .group = N, .head = NULL CBINIT() };
	lockSize = sizeof( Barrier ) + b.group * sizeof( Node );
} // ctor

void __attribute__((noinline)) dtor() {
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "gcc -Wall -Wextra -std=gnu11 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierStack Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
