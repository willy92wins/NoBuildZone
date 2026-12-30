"""Float32 projection model for NBZ polygon candidate coverage; not native engine proof."""
import math
import random
import struct
import unittest
from pathlib import Path
# Each operation is rounded to binary32, matching the source-level temporaries.
def f(x):return struct.unpack('f',struct.pack('f',x))[0]
EPS=f(.001)
EPS2=f(EPS*EPS)

def add(a,b):return f(a+b)
def sub(a,b):return f(a-b)
def mul(a,b):return f(a*b)
def dot(a,b):return add(mul(a[0],b[0]),mul(a[1],b[1]))

def segment_distance2(p,a,b):
    ab=(sub(b[0],a[0]),sub(b[1],a[1]));ap=(sub(p[0],a[0]),sub(p[1],a[1]));length=dot(ab,ab)
    if length<=0:return dot(ap,ap)
    t=max(0,min(1,f(dot(ap,ab)/length)))
    q=(add(a[0],mul(ab[0],t)),add(a[1],mul(ab[1],t)))
    d=(sub(p[0],q[0]),sub(p[1],q[1]));return dot(d,d)

def bounds(points):
    return min(p[0] for p in points),min(p[1] for p in points),max(p[0] for p in points),max(p[1] for p in points)

def cell(x,size,world=15360):
    return max(0,min(math.ceil(f(world/size))-1,math.floor(f(x/size))))

def candidate_hit(box,p,size=128):
    x0,z0,x1,z1=box; a,b,c,d=cell(x0,size),cell(z0,size),cell(x1,size),cell(z1,size)
    if (c-a+1)*(d-b+1)>4096:return True
    return a<=cell(p[0],size)<=c and b<=cell(p[1],size)<=d

def padded(box,pad):
    x0,z0,x1,z1=box;return sub(x0,pad),sub(z0,pad),add(x1,pad),add(z1,pad)

def r1(points):return padded(bounds(points),EPS)

def candidate_polygon_bounds(points):
    endpoints=list(points)
    for i,a in enumerate(points):
        b=points[(i+1)%len(points)]
        endpoints.append((add(a[0],sub(b[0],a[0])),add(a[1],sub(b[1],a[1]))))
    return padded(bounds(endpoints),mul(2,EPS))

def boundary_contains(points,p):
    return any(segment_distance2(p,a,points[(i+1)%len(points)])<=EPS2 for i,a in enumerate(points))

def synthetic_contains(points,p):
    # Interior ray crossing here is only a synthetic oracle, not Math2D.
    if boundary_contains(points,p):return True
    inside=False
    for i,a in enumerate(points):
        b=points[(i+1)%len(points)]
        if (a[1]>p[1])!=(b[1]>p[1]):
            x=a[0]+(p[1]-a[1])*(b[0]-a[0])/(b[1]-a[1])
            if p[0]<x:inside=not inside
    return inside


def indexed_contains(points,p,size=128):
    return candidate_hit(candidate_polygon_bounds(points),p,size) and synthetic_contains(points,p)

class ProjectionModel(unittest.TestCase):
    def test_confirmed_r1_numerical_case(self):
        points=[(f(12288),f(160)),(f(128.0010986328125),f(160)),(f(128.0010986328125),f(192)),(f(12288),f(192))]
        p=(f(127.99999237060546875),f(160))
        self.assertTrue(boundary_contains(points,p))
        self.assertFalse(candidate_hit(r1(points),p))
        self.assertTrue(candidate_hit(candidate_polygon_bounds(points),p))

    def test_long_edges_seeded(self):
        rng=random.Random(8)
        n=0
        for _ in range(2200):
            size=rng.choice([32,37,127,128,255,511,2048]);edge=rng.randrange(1,8)*size
            a=(f(rng.uniform(2000,15000)),f(rng.uniform(20,15000)))
            b=(f(edge+rng.uniform(-.003,.003)),f(rng.uniform(20,15000)))
            c=(f(b[0]+rng.uniform(1,30)),f(b[1]+rng.uniform(1,30)))
            points=[a,b,c]
            if rng.getrandbits(1):points.reverse()
            if rng.getrandbits(1):points.append(points[-1])
            p=(f(edge+rng.uniform(-.002,.002)),f(b[1]+rng.uniform(-.002,.002)))
            if boundary_contains(points,p):
                n+=1;self.assertTrue(candidate_hit(candidate_polygon_bounds(points),p,size))
        self.assertGreater(n,50)

    def test_concave_reversed_duplicate_single_and_mixed(self):
        concave=[(256.,256.),(512.,256.),(512.,384.),(384.,384.),(384.,512.),(256.,512.)]
        duplicate=[(768.,768.),(960.,768.),(960.,960.),(960.,960.),(768.,768.)]
        fixtures=[concave,concave[::-1],duplicate,duplicate[::-1]]
        queries=[(300.,300.),(448.,448.),(f(384.0005),448.),(f(384.0015),448.),(920.,850.),(f(960.0005),f(960.0005)),(f(960.0015),f(960.0015)),(1500.,1500.)]
        for poly in fixtures:
            for point in queries:
                self.assertEqual(indexed_contains(poly,point),synthetic_contains(poly,point))
        for point in queries:
            self.assertEqual(any(indexed_contains(poly,point) for poly in (concave,duplicate)),any(synthetic_contains(poly,point) for poly in (concave,duplicate)))

    def test_exact_cap_then_fallback(self):
        points=[(65.,65.),(2095.,65.),(2095.,2095.),(65.,2095.)]
        box=candidate_polygon_bounds(points);x0,z0,x1,z1=box
        self.assertEqual((cell(x1,32)-cell(x0,32)+1)*(cell(z1,32)-cell(z0,32)+1),4096)
        self.assertTrue(candidate_hit(box,(65.,65.),32))
        points=[(64.,65.),(2095.,65.),(2095.,2095.),(64.,2095.)]
        box=candidate_polygon_bounds(points);x0,z0,x1,z1=box
        self.assertGreater((cell(x1,32)-cell(x0,32)+1)*(cell(z1,32)-cell(z0,32)+1),4096)
        self.assertTrue(candidate_hit(box,(64.,65.),32))

if __name__=='__main__':unittest.main()
