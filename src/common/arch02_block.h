#pragma once
#include "xex/lzx.h"
#include <span>
#include <stdexcept>

namespace arch02 {
// Arch02's XMem blocks contain one or two framed 32KiB LZX pieces.
inline std::vector<uint8_t> XMem(std::span<const uint8_t> b, size_t expected) {
    const auto require=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    require(expected && expected<=65536,"Invalid XMem output size");
    std::vector<uint8_t> stream; size_t at=0,output=0;
    while(at<b.size() && output<expected) {
        require(b.size()-at>=2,"Truncated XMem frame");
        size_t out=32768,n;
        if(b[at]==255) {
            require(b.size()-at>=5,"Truncated short XMem frame");
            out=size_t(b[at+1])<<8|b[at+2]; n=size_t(b[at+3])<<8|b[at+4];at+=5;
        } else {n=size_t(b[at])<<8|b[at+1];at+=2;}
        require(n && n<=b.size()-at && out && out<=expected-output,"Invalid XMem frame bounds");
        stream.insert(stream.end(),b.begin()+at,b.begin()+at+n);at+=n;output+=out;
    }
    require(output==expected && at==b.size(),"XMem frame size mismatch");
    std::vector<uint8_t> result;
    require(xex::LzxDecompress(stream.data(),stream.size(),1u<<17,expected,result) && result.size()==expected,
            "Could not decode Arch02 block");
    return result;
}
}  // namespace arch02
