/* Entry point shared by every platform: bring up Setu, run, report. */
#include "pariksha.h"

int main(void)
{
    setu_init();
    setu_exit(pariksha_run_all());
}
