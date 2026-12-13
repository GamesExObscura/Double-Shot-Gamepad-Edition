// SPDX-License-Identifier: MIT
#pragma once
// fd_set and FD_SET are supplied by the platform socket header before inclusion.
template<class Set>
inline int add_media_receive_fds(Set& readset,int maximum,int video,int audio){
    const int descriptors[2]={audio,video};
    for(const int fd:descriptors)if(fd>=0){FD_SET(fd,&readset);if(fd>maximum)maximum=fd;}
    return maximum;
}
