"""Synthetic rectangle candidate coverage model (R2 padding); not native Math2D."""
import math
import random
import struct
import unittest
EPS = 0.001
CELL = 128.0
WORLD = 15360.0
MAX_CELLS = 4096

def f32(x):
    return struct.unpack('f',struct.pack('f',x))[0]


def cell(x, size=CELL, world=WORLD):
    return max(0,min(math.ceil(f32(f32(world)/f32(size)))-1, math.floor(f32(f32(x)/f32(size)))))


def indexed(bounds, x, z, polygon=True, pad=False, enabled=True, size=CELL, world=WORLD):
    if not enabled:
        return False
    x0,z0,x1,z1=bounds
    p=f32(2*EPS) if polygon and pad else 0
    x0,z0,x1,z1=f32(x0-p),f32(z0-p),f32(x1+p),f32(z1+p)
    cx0,cx1=cell(x0,size,world),cell(x1,size,world)
    cz0,cz1=cell(z0,size,world),cell(z1,size,world)
    if (cx1-cx0+1)*(cz1-cz0+1)>MAX_CELLS:
        return True
    return cx0<=cell(x,size,world)<=cx1 and cz0<=cell(z,size,world)<=cz1


def rect_contains(bounds, x, z):
    x0,z0,x1,z1=bounds
    x,z=f32(x),f32(z)
    dx=max(f32(x0-x),f32(x-x1),0.0)
    dz=max(f32(z0-z),f32(z-z1),0.0)
    return f32(f32(dx*dx)+f32(dz*dz))<=f32(f32(EPS)*f32(EPS))


class BoundaryModel(unittest.TestCase):
    def test_confirmed_cell_boundary(self):
        rect=(128,128,192,192)
        q=(127.9995,160)
        self.assertTrue(rect_contains(rect,*q))
        self.assertFalse(indexed(rect,*q))
        self.assertTrue(indexed(rect,*q,pad=True))

    def test_all_edges_and_negative_world_clamp(self):
        for bounds in ((128,128,256,256),(64,64,127.9996,127.9996),(-128,-128,0,0),(15232,15232,15360,15360)):
            x0,z0,x1,z1=bounds;mx=(x0+x1)/2;mz=(z0+z1)/2
            points=[(x0-.0005,mz),(x1+.0005,mz),(mx,z0-.0005),(mx,z1+.0005),(x0,z0),(x1,z1),(mx,mz)]
            for q in points:
                if rect_contains(bounds,*q):
                    self.assertTrue(indexed(bounds,*q,pad=True))

    def test_seeded_direct_index_consistency(self):
        rng=random.Random(7)
        for _ in range(1500):
            size=rng.choice([32,37,127,128,255,511,2048]);x0=rng.randrange(-2,25)*size;z0=rng.randrange(-2,25)*size;x1=x0+rng.randint(1,4)*size;z1=z0+rng.randint(1,4)*size
            bounds=(x0,z0,x1,z1)
            q=rng.choice([(x0-rng.random()*.001,(z0+z1)/2),(x1+rng.random()*.001,(z0+z1)/2),((x0+x1)/2,z0-rng.random()*.001),((x0+x1)/2,z1+rng.random()*.001)])
            if rect_contains(bounds,*q):
                self.assertTrue(indexed(bounds,*q,pad=True,size=size))

    def test_disabled_and_unchanged_non_polygon(self):
        bounds=(128,128,256,256)
        self.assertFalse(indexed(bounds,128,128,pad=True,enabled=False))
        for x in (127.9995,128,255,256.0005,512):
            for z in (127.9995,128,255,256.0005,512):
                self.assertEqual(indexed(bounds,x,z,polygon=False,pad=True),indexed(bounds,x,z,polygon=False))

    def test_corner_translated_and_exterior(self):
        for origin in (32,128,4096,8192,15360):
            bounds=(origin,origin,origin+32,origin+32)
            for dx in (-0.0005,0.0,0.0005):
                for dz in (-0.0005,0.0,0.0005):
                    q=(origin+dx,origin+dz)
                    if rect_contains(bounds,*q):
                        self.assertTrue(indexed(bounds,*q,pad=True,size=32))
            # Index may over-select, but final membership still comes from Contains.
            q=(origin-4,origin+16)
            self.assertFalse(rect_contains(bounds,*q))
            self.assertFalse(indexed(bounds,*q,pad=True,size=32) and rect_contains(bounds,*q))

    def test_large_fallback(self):
        bounds=(128,128,12800,12800)
        self.assertTrue(indexed(bounds,127.9995,160,pad=True,size=32))

if __name__=='__main__':
    unittest.main()
