import QtQuick

Canvas {
  required property string symbol
  required property color ink
  width: 24
  height: width
  onInkChanged: requestPaint()
  onWidthChanged: requestPaint()
  onSymbolChanged: requestPaint()
  onVisibleChanged: requestPaint()
  onPaint: {
    const c=getContext("2d")
    c.reset()
    c.scale(width/28,height/28)
    c.strokeStyle=ink
    c.fillStyle=ink
    c.lineWidth=2
    c.lineCap="butt"
    c.lineJoin="miter"
    function p(a,fill) {
      c.beginPath(); c.moveTo(a[0],a[1])
      for(let i=2;i<a.length;i+=2)c.lineTo(a[i],a[i+1])
      if(fill)c.fill();else c.stroke()
    }
    function arc(x,y,r,start,end) {c.beginPath();c.arc(x,y,r,start,end);c.stroke()}
    function box(x,y,w,h,r) {c.beginPath();c.roundedRect(x,y,w,h,r,r);c.stroke()}
    switch(symbol){
    case "Louder":case "Quieter":
      c.lineWidth=2.6;p([3,14,25,14]);if(symbol==="Louder")p([14,3,14,25]);break
    case "Mute": case "Muted":
      p([1,10,7,10,14,4,14,24,7,18,1,18],true)
      if(symbol==="Muted") {p([18,10,26,18]);p([18,18,26,10])}
      else {arc(14,14,6,-.8,.8);arc(14,14,11,-.8,.8)}
      break
    case "TV":case "Home":
      c.lineWidth=2.2;box(1.5,4,25,17,0);p([9,24,19,24]);break
    case "Play":
      p([1,4,14,14,1,24],true)
      c.fillRect(16,4,4,20); c.fillRect(23,4,4,20); break
    case "Resume":p([6,3,24,14,6,25],true);break
    case "Pause":c.fillRect(6,4,6,20); c.fillRect(16,4,6,20);break
    case "Back": c.lineWidth=4.2;p([19,3,8,14,19,25]);break
    case "Chevron": c.lineWidth=3.5;p([4,9,14,19,24,9]);break
    case "Up": c.lineWidth=3;p([5,18,14,9,23,18]);break
    case "Pad":
      for (let x=4;x<=20;x+=8) for (let y=4;y<=20;y+=8) c.fillRect(x,y,4,4)
      break
    case "Info":
      arc(14,14,11,0,6.284); c.lineWidth=2.5;p([14,13,14,20]);c.fillRect(12.75,7,2.5,2.5); break
    case "Captions":
      box(1.5,4,25,20,0);c.lineWidth=2.4
      for(let x of [11,22]) p([x,10,x-4,10,x-5,12,x-5,16,x-4,18,x,18])
      break
    case "Rewind":case "Forward":
      c.save()
      if(symbol==="Forward"){c.translate(28,0);c.scale(-1,1)}
      arc(14,15,11,-1.86,3.65);p([14,1,10,4.5,14,8]);c.restore()
      c.lineWidth=1.7;p([8,13,10,11.5,10,19]);box(14,11.5,5.5,7.5,2.6);break
    case "Previous":case "Next":case "BrowserBack":case "BrowserForward":
      if(symbol==="Next"||symbol==="BrowserForward"){c.translate(28,0);c.scale(-1,1)}
      if(symbol.indexOf("Browser")===0){p([13,5,4,14,13,23]);p([4,14,24,14])}
      else {p([6,5,6,23]);p([22,5,9,14,22,23],true)}
      break
    case "Queue":case "Guide":
      for(let y of [7,14,21]){p([3,y,4,y]);p([9,y,25,y])}break
    case "Rotate": case "Refresh": arc(14,14,10,-1,4.6);p([22,3,22,10,15,10]);break
    case "Close":p([6,6,22,22]);p([6,22,22,6]);break
    case "ChannelUp":case "ChannelDown":
      p([4,14,24,14]);if(symbol==="ChannelUp")p([14,4,14,24]);break
    case "Keyboard":box(1,6,26,16,2);p([8,18,20,18]);for(let x of [6,10,14,18,22])p([x,11,x,12]);break
    }
  }
}
