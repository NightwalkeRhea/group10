#ifndef PROJDEFS_H
#define PROJDEFS_H

/* Minimal FreeRTOS projdefs.h replacement for unit tests */

#ifndef pdPASS
#define pdPASS ( ( BaseType_t ) 1 )
#endif

#ifndef pdFAIL
#define pdFAIL ( ( BaseType_t ) 0 )
#endif

#endif /* PROJDEFS_H */
