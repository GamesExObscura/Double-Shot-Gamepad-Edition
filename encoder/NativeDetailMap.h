// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>
// Protect thin, high-contrast strokes wherever they occur. This analyzes luma;
// it does not blur, resize or replace source pixels, or assume a HUD location.
inline std::vector<float> NativeDetailMap(std::span<const std::uint8_t> luma,unsigned width=864,unsigned height=480,int textMode=0){
    const unsigned columns=width/16,rows=height/16;
    std::vector<unsigned> hits(columns*rows);
    std::vector<std::uint8_t> strokes(width*height);
    auto distance=[](int a,int b){return a>b?a-b:b-a;};
    for(unsigned y=3;y+3<height;++y){const auto* line=luma.data()+y*width;
        for(unsigned x=3;x+3<width;++x){
            const int center=line[x];
            const auto stroke=[&](int a,int b){return distance(a,b)<24&&distance(center,(a+b)/2)>55;};
            const bool across=stroke(line[x-2],line[x+2])||stroke(line[x-3],line[x+3]);
            const auto* pixel=line+x;
            const bool down=stroke(pixel[-2*int(width)],pixel[2*width])||stroke(pixel[-3*int(width)],pixel[3*width]);
            if(across||down)strokes[y*width+x]=1;
        }
    }
    // Segment luma into coarse bands so letter junctions stay connected;
    // connected components of the thin-stroke mask alone split H/E glyphs.
    // Long connected stripes/meshes in 3D scenery are rejected as non-glyphs.
    struct Glyph {unsigned left,right,top,bottom;};std::vector<Glyph> glyphs;
    struct Node {unsigned parent,left,right,top,bottom,pixels,thin;};
    struct Run {unsigned left,right,y,label,band;};
    std::vector<Node> nodes;std::vector<Run> runs;nodes.reserve(width*height/8);runs.reserve(width*height/8);
    std::vector<unsigned> previous,current;previous.reserve(width);current.reserve(width);
    auto find=[&](unsigned i){while(nodes[i].parent!=i){nodes[i].parent=nodes[nodes[i].parent].parent;i=nodes[i].parent;}return i;};
    auto join=[&](unsigned a,unsigned b){a=find(a);b=find(b);if(a==b)return;if(nodes[a].pixels<nodes[b].pixels)std::swap(a,b);
        nodes[b].parent=a;auto& to=nodes[a];const auto& from=nodes[b];to.left=std::min(to.left,from.left);to.right=std::max(to.right,from.right);
        to.top=std::min(to.top,from.top);to.bottom=std::max(to.bottom,from.bottom);to.pixels+=from.pixels;to.thin+=from.thin;
    };
    // Scanline runs give the same 8-connected components without flooding all
    // eight neighbors of every source pixel on every frame.
    for(unsigned y=0;y<height;++y){current.clear();unsigned firstPrevious=0;
        for(unsigned x=0;x<width;){const auto left=x,band=unsigned(luma[y*width+x]>>6);unsigned thin=0;
            do{thin+=strokes[y*width+x];++x;}while(x<width&&unsigned(luma[y*width+x]>>6)==band);
            const unsigned right=x-1,label=unsigned(nodes.size());nodes.push_back({label,left,right,y,y,right-left+1,thin});
            runs.push_back({left,right,y,label,band});current.push_back(unsigned(runs.size()-1));
            while(firstPrevious<previous.size()&&runs[previous[firstPrevious]].right+1<left)++firstPrevious;
            for(unsigned p=firstPrevious;p<previous.size();++p){const auto& peer=runs[previous[p]];if(peer.left>right+1)break;if(peer.band==band)join(label,peer.label);}
        }
        previous.swap(current);
    }
    std::vector<bool> valid(nodes.size()),flatGlyph(columns*rows);
    for(unsigned i=0;i<nodes.size();++i){const auto& node=nodes[i];if(node.parent!=i)continue;const auto w=node.right-node.left+1,h=node.bottom-node.top+1;
        if(h<5||h>32||w<2||w>48||w>h*4||node.pixels<6||node.pixels>600||node.thin<4)continue;
        valid[i]=true;if(w<=h*2)glyphs.push_back({node.left,node.right,node.top,node.bottom});
        if(textMode>=3){
            unsigned low=255,high=0,count=0;
            for(const int sy:{int(node.top)-3,int(node.bottom)+3})if(sy>=0&&sy<int(height))
                for(unsigned sx=node.left>2?node.left-2:0;sx<std::min(width,node.right+3);++sx){const auto v=luma[unsigned(sy)*width+sx];low=std::min(low,unsigned(v));high=std::max(high,unsigned(v));++count;}
            if(count>=4&&high-low<=18)for(unsigned by=node.top/16;by<=node.bottom/16;++by)for(unsigned bx=node.left/16;bx<=node.right/16;++bx)flatGlyph[by*columns+bx]=true;
        }
    }
    for(const auto& run:runs)if(valid[find(run.label)])for(unsigned x=run.left;x<=run.right;++x)++hits[(run.y/16)*columns+x/16];
    // Connected stroke filtering can split a letter. Bridge nearby glyphs on
    // the same baseline so an omitted fragment cannot blur a word's middle.
    std::vector<bool> textLine(columns*rows);
    for(const auto& glyph:glyphs){
        const auto h=glyph.bottom-glyph.top+1;unsigned matches=0;
        unsigned left=glyph.left,right=glyph.right,top=glyph.top,bottom=glyph.bottom;
        for(const auto& peer:glyphs){
            const auto ph=peer.bottom-peer.top+1;
            if(distance(int(glyph.bottom),int(peer.bottom))>int(std::max(2u,h/5))||ph*2<h||h*2<ph)continue;
            const auto gap=glyph.left>peer.right?glyph.left-peer.right:peer.left>glyph.right?peer.left-glyph.right:0;
            if(gap>3*h)continue;++matches;left=std::min(left,peer.left);right=std::max(right,peer.right);top=std::min(top,peer.top);bottom=std::max(bottom,peer.bottom);
        }
        if(matches<unsigned(textMode>=3?2:3))continue;
        for(unsigned y=top/16;y<=bottom/16;++y)for(unsigned x=left/16;x<=right/16;++x)textLine[y*columns+x]=true;
    }
    std::vector<float> offsets(columns*rows,0);
    for(unsigned y=0;y<rows;++y)for(unsigned x=0;x<columns;++x){const auto i=y*columns+x;
        if(textMode==1?!textLine[i]:textMode>=3?(!textLine[i]&&!flatGlyph[i]):(hits[i]<4&&!textLine[i]))continue;
        offsets[i]=-17.0f;
        // A small halo protects the rest of a glyph crossing a macroblock edge.
        // Keep the halo weaker to avoid assigning expensive text quality to
        // large neighboring textures merely because they border a caption.
        const int radius=textMode?2:1;
        for(int dy=-radius;dy<=radius;++dy)for(int dx=-radius;dx<=radius;++dx){const int nx=int(x)+dx,ny=int(y)+dy;
                if(nx>=0&&ny>=0&&nx<int(columns)&&ny<int(rows))offsets[ny*columns+nx]=std::min(offsets[ny*columns+nx],std::max(std::abs(dx),std::abs(dy))<=1?-10.0f:-5.0f);
        }
    }
    if(textMode>=4)for(unsigned by=0;by<rows;++by)for(unsigned bx=0;bx<columns;++bx){
        const auto at=by*columns+bx;if(offsets[at]!=0)continue;
        unsigned sum=0,squared=0,low=255,high=0,rough=0;
        for(unsigned y=2;y<16;y+=4)for(unsigned x=2;x<16;x+=4){
            const unsigned v=luma[(by*16+y)*width+bx*16+x];sum+=v;squared+=v*v;
            low=std::min(low,v);high=std::max(high,v);
            if(x>2)rough+=std::abs(int(v)-int(luma[(by*16+y)*width+bx*16+x-4]));
        }
        const float variance=float(squared)/16-float(sum)*sum/256;
        const float strength=textMode==4?0.75f:textMode==5?1.25f:1.75f;
        if(high-low>=4&&variance<400)offsets[at]=-strength*(variance<64?1.0f:0.6f);
        else if(textMode>=5&&variance>1600&&rough>420)offsets[at]=strength*0.5f;
    }
    return offsets;
}
