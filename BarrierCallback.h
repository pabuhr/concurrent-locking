#pragma once

#ifndef CBDELAY
#define CBDELAY 30
#endif // CBDELAY

#ifdef CALLBACK
	static VTYPE mytid;
	typedef void (* CBTYPE)( void );
	void callbacktest() {
		mytid = pthread_self();
		for ( TYPE k = 0; k < CBDELAY; k += 1 ) {
			if ( UNLIKELY( mytid != pthread_self() ) ) { fprintf( stderr, "callback interference\n" ); abort(); }
			Pause();
		} // for
	} // callbacktest

	#define CB( text... ) text
	#ifdef CBCHECK
		#define CBCHK( text... ) text
	#else
		#define CBCHK( text... )
	#endif // CALLBACK
	#define CBSTART() \
		CBCHK( Fai( b->barcnt, 1 ) )
	#define CBEND() \
		if ( UNLIKELY( b->callback ) ) { \
			WO( Fence(); );			/* ensure compuation data is visible for callback */ \
			b->callback();			/* call action callback before triggering barrier */ \
			Fence();				/* ensure callback data visible for next cycle */ \
		} /* if */ \
		CBCHK( \
			if ( b->barcnt != b->group ) { \
				printf( "***ERROR*** barrier callback failure: barcnt %zu != %zu\n", b->barcnt, b->group ); \
				abort(); \
			} /* if */ \
			b->barcnt = 0; \
			WO( Fence() ) \
		)
	#define CBDECL() \
		CBTYPE callback				/* closure for callback before triggering barrier */ \
		CBCHK(; VTYPE barcnt )		/* check all threads in barrier for callback */
	#define CBINIT() \
		CB(, .callback = callbacktest ) CBCHK(, .barcnt = 0 )
#else
	#define CB( text... )
	#define CBCHK( text... )
	#define CBDECL( text... )
	#define CBINIT( text... )
	#define CBSTART( text... )
	#define CBEND( text... )
#endif // CALLBACK
