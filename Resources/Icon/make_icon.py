import math, sys
def icon(stroke=30, wave=20, fname='out.svg', cycles=4.5):
    K="#111111"; W=1024; els=[]
    def rect(x,y,w,h,r,sw,fill="none"): els.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{r}" fill="{fill}" stroke="{K}" stroke-width="{sw}" stroke-linejoin="round"/>')
    def circ(x,y,r,sw): els.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r:.1f}" fill="none" stroke="{K}" stroke-width="{sw}"/>')
    pad=stroke/2+24; side=W-2*pad; bx=by=pad
    # Device body fills the icon; white fill so it shows on dark docks / taskbars
    rect(bx,by,side,side,64,stroke,"#FFFFFF")
    m=side*0.092; sx,sy=bx+m,by+m; sw_=side-2*m; sh=sw_*0.62
    rect(sx,sy,sw_,sh,28,stroke)
    pts=[]; n=300; x0=sx+sw_*0.06; x1=sx+sw_*0.94; cy=sy+sh/2
    for i in range(n+1):
        t=i/n; x=x0+(x1-x0)*t
        env=min(1,t*10)*(0.4+0.6*math.exp(-t*2.0))
        pts.append(f'{x:.1f},{cy-env*sh*0.32*math.sin(2*math.pi*t*cycles):.1f}')
    els.append(f'<polyline points="{" ".join(pts)}" fill="none" stroke="{K}" stroke-width="{wave}" stroke-linejoin="round" stroke-linecap="round"/>')
    ky=sy+sh+(by+side-(sy+sh))/2; kr=side*0.052
    k1=sx+kr+stroke/2; circ(k1,ky,kr,stroke); circ(k1+2*kr+stroke+side*0.05,ky,kr,stroke)
    bw=side*0.24; bh=side*0.096
    rect(sx+sw_-bw,ky-bh/2,bw,bh,16,stroke)
    open(fname,'w').write(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{W}" viewBox="0 0 {W} {W}">{"".join(els)}</svg>')
icon(30,20,'icon_big.svg')     # 1024 / 512 / 256: detail scaled up from the last version
icon(56,44,'icon_small.svg',3.0)   # for 16-48 px: heavier lines so it stays readable
