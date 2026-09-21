#include <assert.h>
#include "recovery_hold.h"
int main(void) {
 recovery_hold_t s={0};
 assert(recovery_hold_sample(&s,0,false)==0);
 assert(recovery_hold_sample(&s,1190,false)==0);
 assert(recovery_hold_sample(&s,1200,false)==-1);
 s=(recovery_hold_t){0};
 assert(recovery_hold_sample(&s,900,true)==0);
 assert(recovery_hold_sample(&s,1090,true)==0);
 assert(recovery_hold_sample(&s,1100,true)==1);
 s=(recovery_hold_t){0};
 assert(recovery_hold_sample(&s,0,true)==0);
 assert(recovery_hold_sample(&s,100,false)==0);
 assert(recovery_hold_sample(&s,130,true)==0);
 assert(recovery_hold_sample(&s,200,true)==1);
 s=(recovery_hold_t){0};
 assert(recovery_hold_sample(&s,0,true)==0);
 assert(recovery_hold_sample(&s,100,false)==0);
 assert(recovery_hold_sample(&s,150,false)==0);
 assert(recovery_hold_sample(&s,1200,false)==-1);
 return 0;
}
