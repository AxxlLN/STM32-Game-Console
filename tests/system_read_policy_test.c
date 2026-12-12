#include "read_policy.h"
#include <assert.h>

int main(void)
{
    SystemReadRequest request={.token=19,.offset=2048,.bytes=4096,.path="/demo.bin"};
    assert(system_read_valid(&request));
    assert(!system_read_valid(NULL));
    request.bytes=4097;
    assert(!system_read_valid(&request));
    request.bytes=1;
    memset(request.path,'x',sizeof request.path);
    assert(!system_read_valid(&request));
    request.path[0]=0;
    assert(!system_read_valid(&request));
    SystemReadResult reply={.token=19,.bytes=4096,.result=ST_OK};
    char buffer[4096];
    assert(system_read_fits(&reply,buffer,sizeof buffer));
    assert(!system_read_fits(&reply,buffer,4095));
    assert(!system_read_fits(&reply,NULL,4096));
    reply.bytes=0; /* EOF/error without a payload. */
    assert(system_read_fits(&reply,NULL,0));
}
