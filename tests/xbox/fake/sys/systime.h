void t_usleep(unsigned us);   /* the test decides what happens meanwhile */
#define sysUsleep(x) t_usleep(x)
