// EVOLUTION-593: test of EvoPaceCheck (EvoTarget.h): how often it would measure the pace anew, with made up games
#include "../../OptiScaler/framegen/evoswapchain/EvoTarget.h"
#include <cstdio>
#include <deque>
#include <functional>
int run(const char*n,std::function<double(int)>T,double w,double g,bool v=false){ EvoPaceCheck c; std::deque<double>h; int r=0; for(int i=0;i<36000;i++){ double t=T(i); h.push_back(t); if(h.size()>10)h.pop_front(); double a=0; if(h.size()==10){for(double x:h)a+=x/10;} if(c.StartOver(a,t,w,g,v)){r++;h.clear();} } printf("%-46s reinicios en 10 min: %d\n",n,r); return r;}
int main(){ run("juego normal 60, grafica 9 ms",[](int){return .01667;},.0166,.009); run("grafica al limite",[](int i){return i%2?.025:.012;},.004,.018); run("un tiron cada 5 s",[](int i){return i%300?.0167:.2;},.0166,.009); run("limite de otro programa a 30",[](int){return .0333;},.004,.008); run("sincronia vertical a 30",[](int){return .0333;},.004,.008,true); }
