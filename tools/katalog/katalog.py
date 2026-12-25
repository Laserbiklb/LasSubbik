# Каталог бесплатных шрифтов: скачать файлы закреплённой версии google/fonts, записать размеры и контрольные суммы.
#   python katalog.py <версия хранилища> res/catalog/fonts.json <папка для шрифтов>
# Потом образцы: app_tests.exe <та же папка> --katalog — рисует res/catalog/fonts.png и пишет, сколько у шрифта
# начертаний и есть ли в нём русские буквы с «Ё» (поля faces и russian). Сами шрифты в репозиторий не кладутся.
import json,sys,os,hashlib,urllib.request,urllib.parse,concurrent.futures as cf
sha,cat,out=sys.argv[1:4]
j=json.load(open(cat,encoding="utf8"))
files=[(f["name"],x) for f in j["fonts"] for x in f["files"]]
def one(a):
    name,x=a; p=x["path"]; to=os.path.join(out,p.replace("/","__"))
    if not os.path.exists(to):
        u=f"https://raw.githubusercontent.com/google/fonts/{sha}/"+urllib.parse.quote(p)
        for n in range(3):
            try:
                b=urllib.request.urlopen(urllib.request.Request(u,headers={"User-Agent":"font-fetch"}),timeout=25).read(); break
            except Exception as e: err=e
        else: return name,p,str(err)
        open(to+".part","wb").write(b); os.replace(to+".part",to)
    b=open(to,"rb").read()
    if b[:4] not in (b"\0\1\0\0",b"OTTO",b"true"): return name,p,"не шрифт"
    was=x["size"]; x["size"]=len(b); x["sha256"]=hashlib.sha256(b).hexdigest()
    return name,p,None if was in (0,len(b)) else f"размер был {was}, стал {len(b)}"
with cf.ThreadPoolExecutor(8) as ex: r=list(ex.map(one,files))
for n,p,e in r:
    if e: print(n,p,e)
bad=[x for _,x in files if not x["sha256"]]
print("файлов",len(files),"без суммы",len(bad),"всего",sum(x["size"] for _,x in files))
for f in j["fonts"]: f["size"]=sum(x["size"] for x in f["files"])
if not bad:
    j["commit"]=sha
    s=json.dumps(j,ensure_ascii=False,separators=(", ",": ")).replace('{"name"','\n{"name"')
    open(cat,"w",encoding="utf8",newline="\n").write(s+"\n")
