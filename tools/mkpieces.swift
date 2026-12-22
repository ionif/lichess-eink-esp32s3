// mkpieces - draws the chess pieces for lichess.c and writes pieces.h (run on a Mac: swift mkpieces.swift).
// Simple shapes of our own, 56x56: for each piece a body mask; lichess.c outlines white pieces in
// black and fills black pieces, with a white edge so they stand out on grey squares.
import AppKit
let N=56
func mask(_ draw:(CGContext)->Void)->[UInt8]{
    var px=[UInt8](repeating:0,count:N*N)
    let c=CGContext(data:&px,width:N,height:N,bitsPerComponent:8,bytesPerRow:N,space:CGColorSpaceCreateDeviceGray(),bitmapInfo:0)!
    c.translateBy(x:0,y:CGFloat(N));c.scaleBy(x:1,y:-1)
    c.setFillColor(gray:1,alpha:1);c.setStrokeColor(gray:1,alpha:1)
    draw(c)
    return px.map{$0>=128 ? 1:0}
}
func poly(_ c:CGContext,_ p:[(CGFloat,CGFloat)]){c.move(to:CGPoint(x:p[0].0,y:p[0].1));for q in p.dropFirst(){c.addLine(to:CGPoint(x:q.0,y:q.1))};c.closePath();c.fillPath()}
func disc(_ c:CGContext,_ x:CGFloat,_ y:CGFloat,_ r:CGFloat){c.fillEllipse(in:CGRect(x:x-r,y:y-r,width:2*r,height:2*r))}
func base(_ c:CGContext){c.fill(CGRect(x:10,y:44,width:36,height:7));c.fill(CGRect(x:14,y:40,width:28,height:5))}
// Cut-outs (detail lines) are drawn with clear
func cut(_ c:CGContext,_ f:(CGContext)->Void){c.saveGState();c.setBlendMode(.clear);f(c);c.restoreGState()}
let pieces:[(String,(CGContext)->Void)]=[
 ("P",{c in base(c);poly(c,[(20,40),(36,40),(33,27),(23,27)]);disc(c,28,22,8)}),
 ("N",{c in base(c);poly(c,[(15,40),(41,40),(41,30),(38,18),(31,9),(27,6),(26,11),(20,14),(10,27),(12,32),(17,32),(24,27),(25,30),(18,38)])
        cut(c,{c in disc(c,24,17,2)})}),
 ("B",{c in base(c);poly(c,[(21,40),(35,40),(32,33),(24,33)]);c.fillEllipse(in:CGRect(x:18,y:11,width:20,height:25));disc(c,28,9,3.5)
        cut(c,{c in c.setLineWidth(2.5);c.move(to:CGPoint(x:31,y:17));c.addLine(to:CGPoint(x:25,y:25));c.strokePath()})}),
 ("R",{c in base(c);c.fill(CGRect(x:17,y:20,width:22,height:21));c.fill(CGRect(x:13,y:10,width:30,height:11))
        cut(c,{c in c.fill(CGRect(x:19,y:10,width:5,height:5));c.fill(CGRect(x:32,y:10,width:5,height:5))})}),
 ("Q",{c in base(c);poly(c,[(17,40),(39,40),(44,16),(36,28),(33,12),(28,27),(23,12),(20,28),(12,16)])
        for (x,y) in [(12,15),(23,11),(33,11),(44,15)] {disc(c,CGFloat(x),CGFloat(y),3.5)};disc(c,28,9,3.5)}),
 ("K",{c in base(c);poly(c,[(17,40),(39,40),(42,27),(34,21),(22,21),(14,27)]);c.fill(CGRect(x:26,y:5,width:4,height:17));c.fill(CGRect(x:21,y:9,width:14,height:4))}),
]
var out="// Chess pieces for lichess.c, 56x56, made by mkpieces.swift (our own drawings). Rows of 7 bytes, top\n// bit = leftmost pixel, bit set = inside the piece. Order: P N B R Q K.\n#define PIECE_N 56\nstatic const unsigned char piece_mask[6][56][7]={\n"
for (name,f) in pieces {
    let m=mask(f)
    out+="  { // \(name)\n"
    for y in 0..<N {
        var row:[String]=[]
        for bx in 0..<7 {var b=0;for k in 0..<8 {if m[y*N+bx*8+k] != 0 {b|=0x80>>k}};row.append(String(format:"0x%02x",b))}
        out+="    {"+row.joined(separator:",")+"},\n"
    }
    out+="  },\n"
}
out+="};\n"
try! out.write(toFile:"pieces.h",atomically:true,encoding:.utf8)
