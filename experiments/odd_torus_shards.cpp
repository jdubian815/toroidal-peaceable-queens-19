// Threshold decision on odd tori, with a fixed node budget.
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <queue>
#include <numeric>
#include <string>
#include <vector>
#include <unordered_set>

using Mask = uint32_t;

struct Flow {
    struct Edge {int to, reverse, cap;};
    std::vector<std::vector<Edge>> adj;
    std::vector<int> level, cursor;

    explicit Flow(int n) : adj(n), level(n), cursor(n) {}

    void add(int from,int to,int cap) {
        if (!cap) return;
        const int reverse = adj[to].size(), forward = adj[from].size();
        adj[from].push_back({to,reverse,cap});
        adj[to].push_back({from,forward,0});
    }

    int push(int v,int sink,int limit) {
        if (v==sink) return limit;
        for (int& i=cursor[v]; i<static_cast<int>(adj[v].size()); ++i) {
            auto& e=adj[v][i];
            if (!e.cap || level[e.to]!=level[v]+1) continue;
            const int sent=push(e.to,sink,std::min(limit,e.cap));
            if (sent) {
                e.cap-=sent;
                adj[e.to][e.reverse].cap+=sent;
                return sent;
            }
        }
        return 0;
    }

    int maximum(int source,int sink) {
        int flow=0;
        for (;;) {
            std::fill(level.begin(),level.end(),-1);
            level[source]=0;
            std::queue<int> queue;
            queue.push(source);
            while (!queue.empty()) {
                const int v=queue.front(); queue.pop();
                for (const auto& e : adj[v]) if (e.cap && level[e.to]<0) {
                    level[e.to]=level[v]+1;
                    queue.push(e.to);
                }
            }
            if (level[sink]<0) return flow;
            std::fill(cursor.begin(),cursor.end(),0);
            while (int sent=push(source,sink,1000000)) flow+=sent;
        }
    }
};

struct Decision {
    const int n, k;
    const uint64_t budget;
    const Mask full;
    std::vector<Mask> white, black;
    uint64_t nodes = 0, roots = 0, pruned_roots = 0;
    bool stopped = false;
    bool cut_enabled = false;
    uint64_t cut_pruned = 0, parity_pruned = 0;
    bool parity_enabled = false;
    bool pivot_enabled = false;
    std::vector<int> parity_caps;
    std::vector<int> order;
    const std::array<Mask,19>* row_parts = nullptr;
    const std::array<Mask,19>* col_parts = nullptr;
    std::array<Mask,19> current_sig={};
    int current_cap=-1;
    const std::vector<Mask>* canonical = nullptr;
    Mask floor_mask=0, witness_w=0,witness_b=0;
    bool fast=false;

    bool pareto(Mask w,Mask b) const {
        int dp[63], next[63];
        std::fill(dp,dp+k+1,-1);
        dp[0]=0;
        int ymax=0;
        for(int i=0;i<n;++i) {
            int u=std::popcount(white[i]&w), v=std::popcount(black[i]&b);
            if(!u && !v) continue;
            int newmax=std::min(k,ymax+u);
            std::fill(next,next+newmax+1,-1);
            for(int j=0;j<=ymax;++j) if(dp[j]>=0) {
                const int z=std::min(k,j+u);
                next[z]=std::max(next[z],dp[j]);
                next[j]=std::max(next[j],dp[j]+v);
            }
            std::copy(next,next+newmax+1,dp);
            ymax=newmax;
            if(ymax==k && dp[k]>=k) return true;
        }
        return false;
    }

    bool leaf(Mask w,Mask b) {
        if(canonical && (*canonical)[w]<floor_mask) return false;
        if(!reachable(w,b,k,k)) return false;
        // Recover the orientation of the remaining family using suffix feasibility.
        auto saved_w=white,saved_b=black;
        for(int i=0;i<n;++i) {
            const auto old=black[i];
            black[i]=0;
            if(reachable(w,b,k,k)) witness_w|=Mask{1}<<i;
            else { black[i]=old; white[i]=0; }
        }
        white=std::move(saved_w); black=std::move(saved_b);
        witness_b=w;
        return true;
    }

    // Each coordinate allows at most one of the two contributions.
    bool reachable(Mask w, Mask b, int a, int z) const {
        // Store possible black scores as a bitset only for small thresholds.
        // The general fallback just skips this optional pruning.
        if (k >= 63) return true;
        const uint64_t complete = uint64_t{1} << k;
        uint64_t dp[63] = {1}, next[63];
        for (int i = 0; i < n; ++i) {
            if (white[i] == 0 && black[i] == 0) continue;
            const int u = std::popcount(white[i] & w);
            const int v = std::popcount(black[i] & b);
            std::fill(next, next+k+1, 0);
            for (int j = 0; j <= k; ++j) {
                next[std::min(k,j+u)] |= dp[j];
                next[j] |= ((dp[j] << v) & (complete-1))
                    | ((dp[j] >> (k-v > 0 ? k-v : 0)) ? complete : 0);
            }
            std::copy(next,next+k+1,dp);
        }
        return (dp[a] >> z) != 0;
    }

    bool visit(int depth, Mask w, Mask b) {
        if (nodes == budget) { stopped = true; return false; }
        ++nodes;
        int aw = 0, ab = 0, sum = 0;
        for (int i = 0; i < n; ++i) {
            const int a = std::popcount(white[i] & w);
            const int z = std::popcount(black[i] & b);
            aw += a; ab += z; sum += std::max(a,z);
        }
        if (aw < k || ab < k || sum < 2*k) return false;
        if (parity_enabled && depth>=6 && (depth%2==0 || depth==n)) {
            const Mask fixed=full^(w&b);
            const int total=std::popcount(fixed);
            int errors=0;
            for(int i=0;i<n;++i) {
                const int h=std::popcount((w^current_sig[i])&fixed);
                errors+=std::min(h,total-h);
                if(errors>current_cap) return false;
            }
        }
        if(fast && (depth==10 || depth==14 || depth==17) && !pareto(w,b)) return false;
        if (depth == n) return leaf(w,b);
        const int line = order[depth];
        if (visit(depth+1,w,b ^ (Mask{1} << line))) return true;
        return !stopped && visit(depth+1,w ^ (Mask{1} << line),b);
    }

    int cut_bound(int alpha,int beta) const {
        const int source=2*n,sink=source+1;
        int total=0;
        Flow flow(sink+1);
        for (int i=0;i<n;++i) {
            flow.add(source,i,alpha*std::popcount(white[i]));
            total+=alpha*std::popcount(white[i])+beta*std::popcount(black[i]);
            for (Mask edges=white[i]|black[i]; edges; edges&=edges-1) {
                const int j=std::countr_zero(edges);
                const bool w=(white[i]>>j)&1;
                flow.add(i,n+j,w ? alpha : beta);
                if (!w) flow.add(n+j,sink,beta);
            }
        }
        return total-flow.maximum(source,sink);
    }

    int parity_cap(int a,int b) const {
        int cap=-1;
        for (int c=1;c<n;++c) for (int d=c;d<n;++d) {
            const int sizes[]={a,b,c,d};
            const int delta=a+b+c+d-2*n;
            int variance=0,odd_min=0;
            for(int x:sizes) {
                variance+=x*(n-x);
                if ((delta-x)%2) odd_min=std::max(odd_min,n-x);
                else odd_min=std::max(odd_min,x);
            }
            if (n*n*variance<k*(8*n*n+2*delta*delta)) continue;
            const int second=variance+delta*delta;
            // Each additional monochrome cell weakens the maximum odd-cell budget.
            const int odd=second-8*k;
            if (odd<std::max(odd_min,n*std::abs(delta))) continue;
            cap=std::max(cap,odd);
        }
        return cap;
    }

    bool near_signature(const Mask* signatures,Mask trial,int cap,int next,int left) const {
        int cost=0;
        for(int i=0;i<n;++i) {
            const int h=std::popcount(signatures[i]^trial);
            cost+=std::min(h,n-h);
            if(cost>cap) break;
        }
        if(cost<=cap) return true;
        if(!left) return false;
        for(int j=next;j<n;++j)
            if(near_signature(signatures,trial^(Mask{1}<<j),cap,j+1,left-1)) return true;
        return false;
    }

    bool pivot_trial(const Mask* sig,Mask trial,int cap,int next,int left,
                     std::unordered_set<Mask>& checked) {
        if(nodes==budget) { stopped=true; return false; }
        ++nodes;
        const Mask representative=std::min(trial,full^trial);
        if (checked.insert(representative).second) {
            int cost=0;
            for(int i=0;i<n;++i) {
                const int h=std::popcount(sig[i]^trial);
                cost+=std::min(h,n-h);
                if(cost>cap) break;
            }
            if(cost<=cap && (reachable(trial,full^trial,k,k) ||
                             reachable(full^trial,trial,k,k))) return true;
        }
        if(!left) return false;
        for(int j=next;j<n && !stopped;++j)
            if(pivot_trial(sig,trial^(Mask{1}<<j),cap,j+1,left-1,checked)) return true;
        return false;
    }

    void signatures_for(Mask* signatures) const {
        for(int i=0;i<n;++i) signatures[i]=(*row_parts)[i]^(*col_parts)[i];
    }

    bool parity_possible(int cap) const {
        if (cap<0) return false;
        Mask signatures[19]={};
        signatures_for(signatures);
        int distances=0;
        for(int i=0;i<n;++i) for(int j=0;j<i;++j) {
            const int h=std::popcount(signatures[i]^signatures[j]);
            distances+=std::min(h,n-h);
            if (distances>(n-1)*cap) return false;
        }
        // A solution of cost <= cap has some row with <= floor(cap/n) errors.
        // Up to global complement its column mask is near that row's signature.
        const int radius=cap/n;
        if(radius>3 || pivot_enabled) return true;
        for(int j=0;j<n;++j)
            if(near_signature(signatures,signatures[j],cap,0,radius)) return true;
        return false;
    }

    bool root(Mask rows, Mask cols) {
        ++roots;
        if (std::popcount(rows)*std::popcount(cols) < k ||
            std::popcount(full^rows)*std::popcount(full^cols) < k) {
            ++pruned_roots;
            return false;
        }
        if (parity_enabled && !parity_possible(
                parity_caps[std::popcount(rows)*n+std::popcount(cols)])) {
            ++pruned_roots;
            ++parity_pruned;
            return false;
        }
        std::fill(white.begin(),white.end(),0);
        std::fill(black.begin(),black.end(),0);
        for (int r = 0; r < n; ++r)
            for (int c = 0; c < n; ++c) {
                const int a = (rows >> r) & 1;
                const int b = (cols >> c) & 1;
                if (a == b)
                    (a ? white : black)[(r+c)%n] |= Mask{1} << ((r-c+n)%n);
            }
        if (!reachable(full,full,k,k)) {
            ++pruned_roots;
            return false;
        }
        if (cut_enabled && (cut_bound(1,1)<2*k || cut_bound(1,2)<3*k ||
                            cut_bound(2,1)<3*k)) {
            ++pruned_roots;
            ++cut_pruned;
            return false;
        }
        if (pivot_enabled) {
            const int cap=parity_caps[std::popcount(rows)*n+std::popcount(cols)];
            const int radius=cap/n;
            if (radius<=3) {
                Mask sig[19]={};
                signatures_for(sig);
                std::unordered_set<Mask> checked;
                for(int j=0;j<n && !stopped;++j)
                    if(pivot_trial(sig,sig[j],cap,0,radius,checked)) return true;
                return false;
            }
        }
        if(parity_enabled) {
            current_cap=parity_caps[std::popcount(rows)*n+std::popcount(cols)];
            signatures_for(current_sig.data());
        }
        for (int j = 0; j < n; ++j) order[j] = j;
        // Visit diagonal lines with more potential white/black cells first.
        std::stable_sort(order.begin(),order.end(),[&](int a,int b) {
            int x=0,y=0;
            for (int j=0;j<n;++j) {
                x += ((white[j]|black[j]) >> a)&1;
                y += ((white[j]|black[j]) >> b)&1;
            }
            return x>y;
        });
        return visit(0,full,full);
    }
};

std::vector<Mask> representatives(int n) {
    const Mask full=(Mask{1}<<n)-1;
    std::vector<Mask> reps;
    for (Mask m=1; m<full; ++m) {
        Mask reverse=0;
        for (int i=0;i<n;++i) reverse |= ((m>>i)&1) << (n-1-i);
        Mask x=m, y=reverse;
        bool minimal=true;
        for (int i=0;i<n;++i) {
            if (x<m || y<m) { minimal=false; break; }
            x=((x<<1)&full)|(x>>(n-1));
            y=((y<<1)&full)|(y>>(n-1));
        }
        if (minimal) reps.push_back(m);
    }
    return reps;
}

// Common multiplication of both coordinates by a unit preserves the four families.
Mask affine_minimum(Mask mask,int n) {
    const Mask full=(Mask{1}<<n)-1;
    Mask best=mask;
    for(int factor=2;factor<n-1;++factor) {
        if (std::gcd(factor,n)!=1) continue;
        Mask scaled=0;
        for (Mask bits=mask;bits;bits&=bits-1)
            scaled|=Mask{1}<<((std::countr_zero(bits)*factor)%n);
        for(int i=0;i<n;++i) {
            best=std::min(best,scaled);
            scaled=((scaled<<1)&full)|(scaled>>(n-1));
        }
    }
    return best;
}

std::array<Mask,19> make_parts(Mask mask,int n,bool row) {
    std::array<Mask,19> result={};
    const int inv2=(n+1)/2;
    for(int u=0;u<n;++u) for(int v=0;v<n;++v) {
        const int index=((u+(row ? v : n-v))*inv2)%n;
        result[u]|=((mask>>index)&1)<<v;
    }
    return result;
}

std::vector<Mask> all_canonical(int n) {
    const Mask full=(Mask{1}<<n)-1;
    std::vector<Mask> keys(full+1,full+1);
    for(Mask mask=0;mask<=full;++mask) if(keys[mask]>full) {
        for(int factor=1;factor<n;++factor) if(std::gcd(factor,n)==1) {
            Mask x=0;
            for(Mask b=mask;b;b&=b-1) x|=Mask{1}<<((std::countr_zero(b)*factor)%n);
            for(int step=0;step<n;++step) {
                keys[x]=keys[full^x]=mask;
                x=((x<<1)&full)|(x>>(n-1));
            }
        }
    }
    return keys;
}

int main(int argc,char** argv) {
    if(argc!=7) return 2;
    const int n=std::stoi(argv[1]),k=std::stoi(argv[2]);
    const auto budget=std::stoull(argv[3]);
    const std::string mode=argv[4];
    const size_t start=std::stoull(argv[5]),end=std::stoull(argv[6]);
    if(n<3 || n>19 || n%2==0 || k<1 || k>=63 || budget==0 || start>end ||
       (mode!="base" && mode!="group" && mode!="pivot" && mode!="fast")) return 2;
    Decision work{n,k,budget,(Mask{1}<<n)-1,std::vector<Mask>(n),
                std::vector<Mask>(n),0,0,0,false,true,0,0,true,mode=="pivot",
                std::vector<int>(n*n,-1),std::vector<int>(n)};
    for(int a=1;a<n;++a) for(int b=1;b<n;++b) work.parity_caps[a*n+b]=work.parity_cap(a,b);
    const auto reps=representatives(n);
    const auto keys=all_canonical(n);
    if(mode!="base") work.canonical=&keys;
    work.fast=mode=="fast";
    std::vector<Mask> affine;
    std::vector<std::array<Mask,19>> rp,cp;
    for(Mask m:reps) {
        affine.push_back(mode=="base"?affine_minimum(m,n):keys[m]);
        rp.push_back(make_parts(m,n,true)); cp.push_back(make_parts(m,n,false));
    }
    size_t planned=0,next=start;
    bool found=false;
    Mask wr=0,wc=0;
    for(size_t i=0;i<reps.size();++i) {
        if(affine[i]!=reps[i]) continue;
        work.row_parts=&rp[i]; work.floor_mask=reps[i];
        for(size_t j=0;j<reps.size();++j) {
            if(affine[j]<reps[i]) continue;
            const size_t index=planned++;
            if(index<start || index>=end || found || work.stopped) continue;
            work.col_parts=&cp[j];
            found=work.root(reps[i],reps[j]);
            if(!work.stopped) next=index+1;
            if(found) {wr=reps[i];wc=reps[j];}
        }
    }
    std::cout<<"{\"n\":"<<n<<",\"target\":"<<k<<",\"mode\":\""<<mode
             <<"\",\"start\":"<<start<<",\"end\":"<<std::min(end,planned)<<",\"next\":"<<next
             <<",\"planned\":"<<planned<<",\"nodes\":"<<work.nodes<<",\"roots\":"<<work.roots
             <<",\"status\":\""<<(found?"feasible":work.stopped?"budget":"infeasible")
             <<"\",\"masks\":["<<wr<<","<<wc<<","<<work.witness_w<<","<<work.witness_b<<"]}\n";
}
