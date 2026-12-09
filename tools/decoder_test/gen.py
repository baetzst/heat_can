import random, sys
random.seed(int(sys.argv[1]) if len(sys.argv)>1 else 1)
mons = {0x80:18,0x81:18,0x84:12,0x88:42,0x89:24,0x92:60,0x9B:36,0x9E:54,0x8A:18}
for _ in range(4000):
    oid = random.choice(list(mons)); dl = mons[oid]
    i = random.choice(range(0, dl-5, 6))
    d = [random.randrange(256) for _ in range(6)]
    if random.random()<.3: d=[random.choice([0,110,55,1,2,3,4,5,0x7f,0x80,0xff]) for _ in range(6)]
    # keep sign-sensitive bytes of JS-ported unsigned quirks small
    print("%x %x %x %s" % (0x400, oid, i, " ".join("%x"%b for b in d)))
