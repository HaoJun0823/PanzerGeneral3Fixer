import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.1-crack.exe"
JS = r'''
var timer = setInterval(function() {
  var m=null; try { m=Process.getModuleByName("PG3Rendr.dll"); } catch(e){}
  if (!m) return; clearInterval(timer);
  var base=m.base;
  Interceptor.attach(base.add(0xed560), {
    onEnter: function(a){ var c=this.context, esp=c.esp;
      this.p=c.ecx;
      var lst=c.ecx.add(0x308).readPointer();
      var out=[]; 
      try {
        if (!lst.isNull()) {
          var e=lst.add(0xc).readPointer();
          e=e.add(4).readPointer();
          var n=0;
          while(!e.isNull() && n<300){ var mo=e.readPointer(); out.push([mo.readS32(), mo.add(4).readS32(), mo.add(8).readS32()]); e=e.add(4).readPointer(); n++; }
        }
      } catch(err){ out.push("ERR:"+err); }
      send({fn:"ed560", w:esp.add(4).readS32(), h:esp.add(8).readS32(), bpp:esp.add(12).readS32(), modes:out});
    },
    onLeave: function(r){ send({fn:"ed560-ret", ret:r.toInt32(), errstr: this.p.isNull()?"":"" }); }
  });
  Interceptor.attach(base.add(0xf4f60), { onEnter: function(a){ var c=this.context,p=c.esp.add(4).readPointer(),arr=[]; for(var i=0;i<8;i++) arr.push(p.add(i*4).readS32()); send({fn:"f4f60", param:arr}); }});
}, 50);
'''
def on_msg(m,d): print("MSG:", m.get("payload", m), flush=True)
pid = frida.spawn([os.path.join(GAME, exe)], cwd=GAME)
s = frida.attach(pid); sc = s.create_script(JS); sc.on('message', on_msg); sc.load(); frida.resume(pid)
time.sleep(6)
try:
  pass
finally:
  try: frida.kill(pid)
  except Exception as e: print("kill",e)
