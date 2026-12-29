import sys
from PIL import Image
o=sys.argv[1]; c=int(sys.argv[2]); ims=[]
for p in sys.argv[3:]:
    i=Image.open(p).convert('RGB'); i.thumbnail((700,420)); ims.append(i)
w=max(i.width for i in ims); h=max(i.height for i in ims)
s=Image.new('RGB',(w*c,h*(-(-len(ims)//c))))
for k,i in enumerate(ims): s.paste(i,(k%c*w,k//c*h))
s.save(o)
