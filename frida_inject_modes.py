import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
JS = r'''
var timer=setInterval(function(){
  var m=null; try{m=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  if(!m) return; clearInterval(timer);
  var b=m.base;
  Interceptor.attach(b.add(0xed560),{onEnter:function(a){
    var t=this.context.ecx, lst=t.add(0x308).readPointer();
    if(lst.isNull()){ send({msg:"no list"}); return; }
    var headPtr=lst.add(0xc).readPointer();   // control block
    var head=headPtr.add(4).readPointer();    // first node
    // collect existing 32bpp modes
    var modes=[], e=head, n=0;
    while(!e.isNull() && n<200){ var mo=e.readPointer(); modes.push([mo.readS32(),mo.add(4).readS32()]); e=e.add(4).readPointer(); n++; }
    send({msg:"existing", count:modes.length});
    // build 16bpp nodes and link them in front
    var last=Process.alloc(0x1000);  // dummy
    var added=0;
    for (var i=modes.length-1;i>=0;i--){
      var mode=Memory.alloc(12);
      mode.writeS32(modes[i][0]); mode.add(4).writeS32(modes[i][1]); mode.add(8).writeS32(16);
      var node=Memory.alloc(8);
      node.writePointer(mode); node.add(4).writePointer(head);
      head=node; added++;
    }
    headPtr.add(4).writePointer(head);
    send({msg:"injected", added:added});
  },onLeave:function(r){ send({ret:r.toInt32()}); }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(12)
from PIL import ImageGrab
ImageGrab.grab().save(r"G:\Projects\PanzerGeneral3Fixer\inject16-shot.png")
try: frida.kill(pid)
except Exception as e: print("kill",e)
