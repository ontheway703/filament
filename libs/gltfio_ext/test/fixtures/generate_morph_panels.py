"""Two primitives, shared mesh nodes and independent translation, rotation and weight clips."""
import sys
import json
import math
from pathlib import Path
import struct

MESH_DEFAULTS = {"omitted": None, "zero": [0,0], "authored": [.125,.75]}
NODE_DEFAULTS = [.25,.5]
TIME = [0., 1., 2.]
TRANSLATION = [(0.,.65,0.), (.4,.65,0.), (0.,.65,0.)]
SCALE = [(1.,1.,1.), (1.125,.75,1.), (1.,1.,1.)]
ROTATION = [(0.,0.,0.,1.), (0.,0.,math.sin(math.pi/12),math.cos(math.pi/12)), (0.,0.,0.,1.)]
SHAPE = [(1.,0.), (0.,1.), (1.,0.)]
GEOMETRY = [
    ([(-1.,-.42,0.),(-.10,-.42,0.),(-.55,.42,0.)], [0,1,2], -.55, (35,-40)),
    ([(.10,-.42,0.),(1.,-.42,0.),(1.,.42,0.),(.10,.42,0.)],[0,1,2,0,2,3],.55,(-25,45)),
]

def pad(data, value):
    return data + value * (-len(data)%4)

def build(weights, boundaries=False, cubic=False):
    views, accessors, primitives, clips = [], [], [], []
    raw=bytearray()
    def store(kind, values, indices=False, target=None):
        columns={"SCALAR":1,"VEC3":3,"VEC4":4}[kind]
        flat=values if columns==1 else [v for row in values for v in row]
        assert len(values)*columns==len(flat)
        data=struct.pack("<"+("H" if indices else "f")*len(flat),*flat)
        offset=len(raw)
        raw.extend(pad(data,b"\0"))
        views.append({"buffer":0,"byteOffset":offset,"byteLength":len(data)})
        if target: views[-1]["target"]=target
        vals=struct.unpack("<"+("H" if indices else "f")*len(flat),data)
        accessors.append({"bufferView":len(views)-1,"componentType":5123 if indices else 5126,
            "count":len(values),"type":kind,
            "min":[min(vals[n::columns]) for n in range(columns)],
            "max":[max(vals[n::columns]) for n in range(columns)]})
        return len(accessors)-1
    def vec3(values):
        return store("VEC3",values,target=34962)
    for i,(verts,indices,cx,angles) in enumerate(GEOMETRY):
        prim={"attributes":{"POSITION":vec3(verts),"NORMAL":vec3([(0.,0.,1.)]*len(verts))},
              "indices":store("SCALAR",indices,indices=True,target=34963),"targets":[]}
        if i==0: prim["material"]=0
        for angle in angles:
            sn,cs=math.sin(math.radians(angle)),math.cos(math.radians(angle))
            pos=[((cs-1)*(x-cx),0.,-sn*(x-cx)) for x,y,z in verts]
            norm=[(sn,0.,cs-1)]*len(verts)
            prim["targets"].append({"POSITION":vec3(pos),"NORMAL":vec3(norm)})
        primitives.append(prim)
    times=store("SCALAR",TIME)
    def clip(name,*data):
        samples,channels=[],[]
        for path,kind,values in data:
            channels.append({"sampler":len(samples),"target":{"node":0,"path":path}})
            samples.append({"input":times,"output":store(kind,values),"interpolation":"LINEAR"})
        clips.append({"name":name,"samplers":samples,"channels":channels})
    clip("Move",("translation","VEC3",TRANSLATION),("scale","VEC3",SCALE))
    clip("Spin",("rotation","VEC4",ROTATION))
    clip("Shape",("weights","SCALAR",[v for pair in SHAPE for v in pair]))
    if cubic:
        # Nonuniform keys exercise tangent scaling by each interval, exact keys and end holds.
        keys = store("SCALAR", [0., 2., 2.5])
        zero = (0., 0., 0.)
        unit = (1., 1., 1.)
        def spline(kind, samples):
            return {"input": keys, "output": store(kind, samples), "interpolation": "CUBICSPLINE"}
        clips[0]["samplers"] = [
            spline("VEC3", [zero,zero,(1.,0.,0.), zero,(1.,0.,0.),(2.,0.,0.), zero,zero,zero]),
            spline("VEC3", [zero,unit,zero, (0.,1.,0.),unit,zero, zero,unit,zero])]
        spin = (0., 0., 1., 0.)
        identity = (0., 0., 0., 1.)
        still = (0., 0., 0., 0.)
        clips[1]["samplers"] = [spline("VEC4",
            [still,identity,spin, still,identity,still, still,identity,still])]
        clips[2]["samplers"] = [spline("SCALAR",
            [0.,0., 0.,0., 1.,0., 0.,0., 1.,0., 0.,0., 0.,0., 0.,1., 0.,0.])]
    if boundaries:
        # Hold the first translation until t=1, then jump at the exact key.
        clips[0]["samplers"][0]["interpolation"] = "STEP"
        # A constant scale channel sets the duration past the translation's last key.
        clips[0]["samplers"][1] = {
            "input": store("SCALAR", [2.5]),
            "output": store("VEC3", [(1.5, 1.5, 1.5)]),
            "interpolation": "LINEAR",
        }
    mesh={"name":"TwoSurfaces","primitives":primitives}
    if weights is not None: mesh["weights"]=weights
    doc={"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
        "nodes":[{"name":"Panel","mesh":0,"translation":TRANSLATION[0],"weights":NODE_DEFAULTS},
                 {"name":"Reference","mesh":0,"translation":[0.,-.65,0.]}],
        "materials":[{"name":"Diffuse","pbrMetallicRoughness":{"metallicFactor":0.,"roughnessFactor":.7}}],
        "meshes":[mesh],"animations":clips,"buffers":[{"byteLength":len(raw)}],"bufferViews":views,"accessors":accessors}
    metadata=pad(json.dumps(doc,separators=(",",":")).encode(),b" ")
    return struct.pack("<4sIII4s",b"glTF",2,28+len(metadata)+len(raw),len(metadata),b"JSON")+metadata+struct.pack("<I4s",len(raw),b"BIN\0")+raw

if __name__ == "__main__":
    for label, weights in MESH_DEFAULTS.items():
        (Path(sys.argv[1]) / f"panel-{label}.glb").write_bytes(build(weights))
    (Path(sys.argv[1]) / "panel-boundaries.glb").write_bytes(build(None, boundaries=True))
    (Path(sys.argv[1]) / "panel-cubic.glb").write_bytes(build(None, cubic=True))
