// Does not support MX callback

#include <pthread.h>
#include "BarrierQuorum.h"

typedef struct CALIGN {
	TYPE CALIGN group;
	TYPE CALIGN threads;
	pthread_barrier_t CALIGN ptb;
	QUORUM_DECL;
} Barrier;

static TYPE PAD1 CALIGN __attribute__(( unused ));		// protect further false sharing
static Barrier b CALIGN;
static TYPE PAD2 CALIGN __attribute__(( unused ));		// protect further false sharing

#define BARRIER_DECL
#define BARRIER_CALL block( &b )

typedef enum { Leader, Follower, QuorumFail } BarrierRet;

static inline BarrierRet block( Barrier * b ) {
	QUORUM_ENTER( b );									// Fence
	int ret = pthread_barrier_wait( &b->ptb );
	if ( UNLIKELY( ret > 0 ) ) abort();					// error code ?
	if ( UNLIKELY( ret == 0 ) ) {						// follower ?
		QUORUM_CHECK( b );								// check for quorum failure and return QuorumFail
		return Follower;
	} // if
	QUORUM_EXIT( b );									// Fence
	return Leader;
} // block

static inline void done( Barrier * b ) {
	QUORUM_DONE( b );
} // done

#include "BarrierWorkerG.c"

void __attribute__((noinline)) ctor() {
	worker_ctor();
	b = (Barrier){ .group = GROUP, .threads = N };
	lockSize = sizeof( Barrier );

	if ( pthread_barrier_init( &b.ptb, NULL, GROUP ) != 0 ) abort();
	QUORUM_CTOR( &b );
} // ctor

void __attribute__((noinline)) dtor() {
	if ( pthread_barrier_destroy( &b.ptb ) != 0 ) abort();
	worker_dtor();
} // dtor

// Local Variables: //
// compile-command: "gcc -Wall -Wextra -std=gnu11 -O3 -DNDEBUG -fno-reorder-functions -DPIN -DBARRIER -DGROUP=4 -DAlgorithm=BarrierGPthread Harness.c -lpthread -lm -D`hostname` -DCFMT" //
// End: //
