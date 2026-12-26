# Эталоны для tests/hear_tests.cpp: что выдают образцы (transformers и qwen_fa_ultra) на придуманном звуке и тексте.
# Запуск: python sluh.py <папка с моделью времени слов> <tokenizer.json> > tests/etalon/sluh.txt
import sys,importlib.util,types,numpy as np
from tokenizers import Tokenizer
from transformers.models.qwen3_asr.feature_extraction_qwen3_asr import Qwen3ASRFeatureExtractor
from transformers.models.qwen3_asr.processing_qwen3_asr import _fix_timestamps
model,words=sys.argv[1:3]
def load(name):
    s=importlib.util.spec_from_file_location('fa.'+name,f'{model}/qwen_fa_ultra/{name}.py'); m=importlib.util.module_from_spec(s); sys.modules[s.name]=m; s.loader.exec_module(m); return m
sys.modules['fa']=types.ModuleType('fa'); features=load('features')
def sound(n):  # тот же звук делает и автотест: линейный конгруэнтный шум поверх двух тонов
    r=1; out=np.zeros(n,np.float32)
    for i in range(n):
        r=(r*1103515245+12345)%2147483648
        out[i]=np.float32(((i*7)%160/160-.5)*.4*((i//3000)%3)+(r/2147483648-.5)*.02)
    return out
x=sound(23456); mel=Qwen3ASRFeatureExtractor()._torch_extract_fbank_features(x)
print('mel',mel.shape[1],*[f'{mel[b,f]:.6g}' for b in range(0,128,7) for f in range(0,mel.shape[1],9)])
c=[0,80,640,1400,1466]; a=features.extract_fixed_center_features(x,c)
print('look',*[f'{a[i,f,k]:.6g}' for i in range(5) for f in range(0,41,8) for k in list(range(0,80,9))+list(range(80,91))])
rng=np.random.default_rng(5)
for k in range(6):
    v=np.sort(rng.integers(0,60,24))*80; j=rng.integers(0,24,[0,1,3,6,9,14][k]); v[j]=rng.integers(0,60,len(j))*80
    if k==5: v[4:9]=4800
    print('order',*v,'|',*_fix_timestamps(v.astype(np.float32)))
t=Tokenizer.from_file(words)
for s in ["Yesterday morning I walked down","don't","iPhone","McDonald's","NASA","12:45, 3.5%  and\n\n next","  two  spaces ","café naïve","Привет, мир!","東京タワーへ","a/b\n/ c...","e\u0301te\u0301","I'LL","🙂 ok","\tтаб\r\n"]:
    print('text',s.encode().hex(),*t.encode(s,add_special_tokens=False).ids)
