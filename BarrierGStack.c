#include "BarrierCallback.h"
#include "BarrierQuorum.h"

typedef struct CALIGN {
	VTYPE gate;
    VSTYPE count;										// position in stack
} Pair; 

typedef struct CALIGN {
	TYPE CALIGN group;
	TYPE CALIGN threads;
	Pair * head CALIGN;
	QUORUM_DECL;
	CBDECL();
} Barrier;

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static Barrier b CALIGN;
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL block( &b )

typedef enum { Leader, Follower, QuorumFail } BarrierRet;

static inline BarrierRet block( Barrier * b ) {
	QUORUM_ENTER( b );
	CBSTART();											// must be first

	STYPE prvcnt;
	Pair ee = { .gate = false, .count = -1 };
	Pair * prev = Fas( b->head, &ee );					// Fence

	if ( UNLIKELY( prev == NULL ) ) {
		if ( b->group == 1 ) {
			CBEND();									// must appear in safe location
			if ( ! Cas( b->head, &ee, NULL ) ) {
				ee.count = 0;
				await( ee.gate );
			} // if
			QUORUM_EXIT( b );							// Fence
			return Leader;
		} // if
		ee.count = 1;
		await( ee.gate );
		QUORUM_CHECK( b );								// Fence
		return Follower;
	} // if

	do { prvcnt = prev->count; } while ( prvcnt < 0 );

	if ( UNLIKELY( prvcnt == (STYPE)b->group - 1 ) ) {	// == 0 if G = 1
		CBEND();										// must appear in safe location
		if ( Cas( b->head, &ee, NULL ) ) {				// Fence
			prev->gate = true;
			QUORUM_EXIT( b );							// Fence
			return Leader;
		} // if
		ee.count = 0;
		await( ee.gate );
		prev->gate = true;
		QUORUM_EXIT( b );								// Fence
		return Leader;
	} // if

	// G > 1

	if ( prvcnt == 0 ) {
		ee.count = 1;
		WO( Fence() ); 
		prev->gate = true ;
		Fence();										// make visible
		await( ee.gate );
		QUORUM_CHECK( b );
		return Follower;
	} // if

	// 0 < prvcnt < G-1
	ee.count = 1 + prvcnt;
	await( ee.gate );
	prev->gate = true;
	Fence();											// make visible
	QUORUM_CHECK( b );
	return Follower;
} // block

static inline void done( Barrier * b ) {
	QUORUM_DONE( b );
} // done

#include "BarrierWorkerG.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b = (Barrier){ .group = GROUP, .threads = N, .head = NULL CBINIT() };
	lockSize = sizeof( Barrier ) + b.group * sizeof( Pair );
	QUORUM_CTOR( &b );
} // ctor

void __attribute__((noinline)) dtor() {
	QUORUM_DTOR( &b );
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "gcc -Wall -Wextra -std=gnu11 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DGROUP=4 -DAlgorithm=BarrierGStack Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
