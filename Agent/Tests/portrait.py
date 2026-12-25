"""Optional numerical comparison to Google's reference CPU evaluator, no photos."""
from pathlib import Path
import ctypes
import hashlib
import sys
import numpy as np
from ai_edge_litert.interpreter import Interpreter

data = Path(sys.argv[1]).read_bytes()
assert hashlib.sha256(data).hexdigest() == "c6748b1253a99067ef71f7e26ca71096cd449baefa8f101900ea23016507e0e0"
run = ctypes.CDLL(sys.argv[2]).cp_verified_portrait_v1
run.argtypes = [ctypes.c_char_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_void_p]
different = bytearray(data)
different[256] ^= 1
assert not run(bytes(different),len(data),None,None)
runtime = Interpreter(model_content=data,num_threads=1)
runtime.allocate_tensors()
rng = np.random.default_rng(901)
for q in [rng.uniform(-1,1,(1,256,256,3)), np.tile(np.linspace(-1,1,256)[None,None,:,None],(1,256,1,3))]:
    rgb = np.ascontiguousarray(q,dtype="f")
    runtime.set_tensor(0,rgb)
    runtime.invoke()
    target = runtime.get_tensor(372)
    actual = np.zeros_like(target)
    assert run(data,len(data),rgb.ctypes.data,actual.ctypes.data)
    print("maximum absolute logit error",np.max(np.abs(target-actual)))
    np.testing.assert_allclose(actual,target,atol=5e-4,rtol=2e-4)
