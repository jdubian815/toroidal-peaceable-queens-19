// Independent root enumeration and exact per-root Gray-code verification.
// No parity, min-cut, or diagonal symmetry pruning in the per-root decision.
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using Mask=uint32_t;
using Root=std::array<Mask,2>;

std::vector<Mask> orbit_keys(int n,bool affine) {
    const Mask full=(Mask{1}<<n)-1, unseen=full+1;
    std::vector<Mask> key(full+1,unseen);
    for(Mask m=0;m<=full;++m) if(key[m]==unseen) {
        for(int a=1;a<n;++a) {
            if(affine ? std::gcd(a,n)!=1 : a!=1 && a!=n-1) continue;
            for(int t=0;t<n;++t) {
                Mask x=0;
                for(int i=0;i<n;++i) if((m>>i)&1u) x|=Mask{1}<<((a*i+t)%n);
                key[x]=m;
                if(affine) key[full^x]=m;
            }
        }
    }
    return key;
}

std::vector<Root> domain(int n) {
    auto affine=orbit_keys(n,true);
    auto dihedral=orbit_keys(n,false);
    std::vector<Mask> rows,cols;
    for(Mask m=1;m+1<affine.size();++m) {
        if(affine[m]==m) rows.push_back(m);
        if(dihedral[m]==m) cols.push_back(m);
    }
    std::vector<Root> roots;
    for(auto r:rows)
        for(auto c:cols) if(affine[c]>=r) roots.push_back({r,c});
    return roots;
}

bool decide(int n,int k,Mask rows,Mask cols,uint64_t& tested,uint64_t& dp_calls) {
    const int a=std::popcount(rows),b=std::popcount(cols);
    if(a*b<k || (n-a)*(n-b)<k) return false;
    // Buckets by sum diagonal. Selecting a sum diagonal updates both
    // color-degree arrays for difference diagonals via the Gray walk.
    std::vector<std::vector<int>> w(n),black(n);
    std::vector<int> dw(n),db(n);
    for(int r=0;r<n;++r) for(int c=0;c<n;++c) {
        int u=(r+c)%n,v=(r-c+n)%n;
        if((rows>>r&1u)&&(cols>>c&1u)) w[u].push_back(v);
        if(!(rows>>r&1u)&&!(cols>>c&1u)) {black[u].push_back(v);++db[v];}
    }
    int sw=0,sb=std::accumulate(db.begin(),db.end(),0);
    for(Mask i=0;i<(Mask{1}<<n);++i) {
        if(i) {
            int j=std::countr_zero(i);
            int change=((i^(i>>1))>>j&1u)?1:-1;
            for(int v:w[j]) dw[v]+=change;
            for(int v:black[j]) db[v]-=change;
            sw+=change*static_cast<int>(w[j].size());
            sb-=change*static_cast<int>(black[j].size());
        }
        ++tested;
        if(sw<k || sb<k) continue;
        int ceiling=0;
        for(int j=0;j<n;++j) ceiling+=std::max(dw[j],db[j]);
        if(ceiling<2*k) continue;
        ++dp_calls;
        // For each possible capped white count keep the largest black count.
        std::vector<int> best(k+1,-1),next(k+1);
        best[0]=0;
        for(int v=0;v<n;++v) {
            std::fill(next.begin(),next.end(),-1);
            for(int x=0;x<=k;++x) if(best[x]>=0) {
                int y=std::min(k,x+dw[v]);
                next[y]=std::max(next[y],best[x]);
                next[x]=std::max(next[x],best[x]+db[v]);
            }
            best.swap(next);
        }
        if(best[k]>=k) return true;
    }
    return false;
}

int main(int argc,char** argv) {
    if(argc<3) return 2;
    int n=std::stoi(argv[1]);
    if(n<3 || n>19 || n%2==0) return 2;
    std::string mode=argv[2];
    const auto roots=domain(n);
    if(mode=="domain") {
        for(auto r:roots) std::cout<<r[0]<<' '<<r[1]<<'\n';
        return 0;
    }
    if(argc!=5 || (mode!="sample" && mode!="full" && mode!="pairs")) return 2;
    int k=std::stoi(argv[3]), count=std::stoi(argv[4]);
    if(k<1 || k>n*n || count<1 || (mode=="full" && n>7)) return 2;
    std::vector<Root> inputs;
    if(mode=="full") {
        for(Mask r=0;r<(1u<<n);++r) for(Mask c=0;c<(1u<<n);++c)
            inputs.push_back({r,c});
    } else if(mode=="pairs") {
        const Mask limit=1u<<n;
        Mask r,c;
        while(std::cin>>r>>c) {
            if(r>=limit || c>=limit) return 2;
            inputs.push_back({r,c});
        }
        if(!std::cin.eof() || inputs.empty()) return 2;
    } else {
        std::vector<Root> candidates;
        for(auto r:roots) {
            int a=std::popcount(r[0]),b=std::popcount(r[1]);
            if(a*b>=k && (n-a)*(n-b)>=k) candidates.push_back(r);
        }
        std::mt19937 rng(193605u+static_cast<unsigned>(k));
        std::shuffle(candidates.begin(),candidates.end(),rng);
        count=std::min(count,static_cast<int>(candidates.size()));
        inputs.assign(candidates.begin(),candidates.begin()+count);
    }
    uint64_t masks=0,dp=0;
    int feasible=0;
    for(auto r:inputs) {
        uint64_t m=0,d=0;
        bool f=decide(n,k,r[0],r[1],m,d);
        masks+=m;dp+=d;feasible+=f;
        if(mode!="full") std::cout<<r[0]<<' '<<r[1]<<' '<<m<<' '<<d<<' '<<f<<'\n';
    }
    std::cerr<<"n="<<n<<" k="<<k<<" mode="<<mode<<" roots="<<inputs.size()
             <<" masks="<<masks<<" dp="<<dp<<" feasible_roots="<<feasible<<'\n';
}
