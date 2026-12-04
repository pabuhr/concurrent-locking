// Debra Hensgen, Raphael Finkel, and Udi Manber, Two Algorithms for Barrier Synchronization, International Journal
// of Parallel Programming, Vol. 17, No. 1, 1988 pp. 11-13

#include "BarrierCallback.h"

typedef	struct {
	TYPE group;
	TYPE LogNPROCS;
	VTYPE BarrierCount;									// which announcement is being used for current tournament
	VTYPE Announcement[2];								// global announcement flags to hold threads until after tournament
	TYPE ** Opponent;									// table of tournament opponents
	struct CALIGN {										// sequester array elements on cache lines
		VTYPE arr;
	} ** Answers;										// flags waited on in each step of the tournament
	CBDECL();
} Barrier;

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static Barrier b CALIGN;
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL block( &b, p );

static inline bool block( Barrier * b, TYPE p ) {
	CBSTART();											// must be first
	TYPE power = 1, LocalBarrierCount;

	LocalBarrierCount = b->BarrierCount;
	for ( typeof(N) instance = 0; instance < b->LogNPROCS; instance += 1 ) {
	  if ( p % power != 0 ) {
			break;										// break out of loop; no longer active
		} // exit
		if ( p > b->Opponent[p][instance] ) {			// loser
			b->Answers[ b->Opponent[p][instance] ][instance].arr = true;
			Fence();
		} else if ( b->Opponent[p][instance] >= b->group ) {
			// win by default if no opponent
		} else {										// winner
			// The following two lines are incorrectly indexed in the paper as b->Answers[b->Opponent[p][instance]][instance].
			// Instead, they should be indexed as b->Answers[p][instance], since the loser sets the opponent flag (the
			// winner's flag). Hence, the winner must check their own flag, if it is set([p]), NOT the flag of the loser
			// (Opponent[p][instance]), since the loser's flag is never set.
			await( b->Answers[p][instance].arr );
			b->Answers[p][instance].arr = false;		// reinit
			Fence();
		} // if
		power += power;
	} // for

	if ( UNLIKELY( p == 0 ) ) {							// process 0 is always the champion
		CBEND();										// must appear in safe location
		b->BarrierCount = (b->BarrierCount + 1) % 2;
		b->Announcement[b->BarrierCount] = false;		// reinit
		b->Announcement[LocalBarrierCount] = true;		// all may proceed
		Fence();
		return true;
	} else {											// not the champion
		await( b->Announcement[LocalBarrierCount] );
		return false;
	} // if
} // block

#include "BarrierWorker.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	TYPE LogNPROCS = Clog2( N );

	lockSize = sizeof( Barrier );
	b = (Barrier){ .group = N, .LogNPROCS = LogNPROCS, .BarrierCount = 0, .Announcement = { false, false } CBINIT() };
	b.Opponent = Allocator( N * sizeof(typeof(b.Opponent[0])) ); // rows
	lockSize += N * sizeof(typeof(b.Opponent[0]));
	b.Answers = Allocator( N * sizeof(typeof(b.Answers[0])) ); // rows
	lockSize += N * sizeof(typeof(b.Answers[0]));
	for ( TYPE i = 0; i < N; i += 1 ) {
		b.Opponent[i] = Allocator( LogNPROCS * sizeof(typeof(b.Opponent[0][0])) ); // cols
		lockSize += LogNPROCS * sizeof(typeof(b.Opponent[0][0]));
		b.Answers[i] = Allocator( LogNPROCS * sizeof(typeof(b.Answers[0][0])) ); // cols
		lockSize += LogNPROCS * sizeof(typeof(b.Answers[0][0]));
	} // for

	TYPE power = 1;
	// must initialize cols first so that power has correct value
	for ( typeof(N) instance = 0; instance < LogNPROCS; instance += 1 ) { // cols
		for ( typeof(N) process = 0; process < N; process += 1 ) { // rows
			b.Opponent[process][instance] = process ^ power;
			b.Answers[process][instance].arr = false;
		} // for
		power += power;
	} // for
} // ctor

void __attribute__((noinline)) dtor() {
	for ( typeof(N) instance = 0; instance < N; instance += 1 ) {
		free( (void *)b.Answers[instance] );
		free( (void *)b.Opponent[instance] );
	} // for
	free( b.Opponent );
	free( b.Answers );
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "gcc -Wall -Wextra -std=gnu11 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DAlgorithm=BarrierTour Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
