import sys
from PIL import Image
for fn in sys.argv[1:]:
    data=open(fn,'rb').read()
    img=Image.new('RGB',(1024,600)); px=img.load()
    for i in range(1024*600):
        v=data[2*i]|(data[2*i+1]<<8)
        px[i%1024,i//1024]=(((v>>11)&31)*255//31,((v>>5)&63)*255//63,(v&31)*255//31)
    img.save(fn.replace('.raw','.png'))
