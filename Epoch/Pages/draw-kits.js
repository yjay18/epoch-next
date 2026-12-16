/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Editable Library pieces in board coordinates.
(function (root) {
'use strict';
const C = typeof module === 'object' ? require('./draw-core') : root.EpochDrawCore;
const kits = [];
let section;
function add(name, elements, tags=[]) {
  const grouped = section==='Wireframes' && elements.length>1;
  if(grouped) {
    const g=C.id();
    elements=elements.map(e=>({...e,g}));
  }
  const box = C.union(elements);
  kits.push({name, section, tags, grouped, elements: C.scene({v:2, elements:elements.map(e => C.translate(e,-box.x,-box.y))}).elements});
}
function shape(type,x,y,w,h,text='',extra={}) {
  // wireframes stay muted; everywhere else labels read in ink
  return {id:C.id(),type,x,y,w,h,stroke:section==='Wireframes'?'muted':'ink',width:1,rough:0,seed:1,font:'sans',...(text ? {text,size:16} : {}),...extra};
}
const line = (points, type='line') => ({...shape(type,0,0,0,0),...C.fromPoints(points)});
// a connector bound to two shapes; C.rebind aims its ends
const link = (a,b,extra={}) => ({...line([0,0,1,1],'arrow'),a:a.id,b:b.id,...extra});
const note = (x,y,text,fill='yellow',w=144,h=100) => shape('sticky',x,y,w,h,text,{fill,stroke:'ink'});
const frame = (x,y,w,h,text) => shape('frame',x,y,w,h,text,{stroke:'muted'});
const rect = (x,y,w,h,text,fill) => shape('rect',x,y,w,h,text,fill ? {fill} : {});
const circle = (x,y,d,text,fill) => shape('ellipse',x,y,d,d,text,{fill});
const words = (x,y,w,text) => shape('text',x,y,w,24,text,{stroke:'ink'});

section = 'Stickers';
const names = 'Thumbs up|Thumbs down|Heart|Star|Fire|Idea|Done|No|Warning|Question|Important|Goal|Launch|Pin|Celebrate|Eyes|Thinking|Smile|Love it|Laugh|Sad|Angry|Thanks|Hundred|Trophy|Bug|Locked|Calendar|Deadline|Money|Growth|Decline|Brain|Edit|Notes|Link|Test|Tools|Ship|Coffee'.split('|');
'👍 👎 ❤️ ⭐ 🔥 💡 ✅ ❌ ⚠️ ❓ ❗ 🎯 🚀 📌 🎉 👀 🤔 😀 😍 😂 😢 😡 🙏 💯 🏆 🐛 🔒 📅 ⏰ 💰 📈 📉 🧠 ✏️ 📝 🔗 🧪 🛠️ 📦 ☕'.split(' ').forEach((emoji,i)=>add(names[i],[shape('text',0,0,60,60,emoji,{size:48})]));
[["Computer", "🖥️"], ["Laptop", "💻"], ["Phone", "📱"], ["Cloud", "☁️"], ["Files", "🗄️"], ["Key", "🔑"], ["Shield", "🛡️"], ["Settings", "⚙️"], ["Plug", "🔌"], ["Globe", "🌐"], ["Signal", "📡"], ["Puzzle", "🧩"], ["Search", "🔍"], ["Chart", "📊"], ["Folder", "📁"], ["Page", "📄"], ["Mail", "✉️"], ["Bell", "🔔"], ["Wait", "⏳"], ["Loop", "🔁"], ["Recycle", "♻️"], ["Fast", "⚡"], ["Slow", "🐢"], ["Wall", "🧱"], ["Robot", "🤖"], ["Person", "👤"], ["People", "👥"], ["Speaking", "🗣️"], ["Chat", "💬"], ["Compass", "🧭"], ["Finish", "🏁"], ["In progress", "🚧"], ["Play", "▶️"], ["Pause", "⏸️"], ["Stop", "⏹️"], ["Up", "⬆️"], ["Down", "⬇️"], ["Left", "⬅️"], ["Right", "➡️"], ["Magic", "✨"]].forEach(([name,emoji])=>add(name,[shape('text',0,0,60,60,emoji,{size:48})]));
section = 'Labels';
for (const pair of 'Done:green|In progress:blue|To do:muted|Blocked:red|Idea:yellow|Question:purple|Decision:teal|Risk:orange|Bug:red|New:accent|Approved:green|Draft:muted|P0:red|P1:orange|P2:yellow|P3:blue|+1:accent|1:ink|2:ink|3:ink|4:ink|5:ink|Yes:green|No:red'.split('|')) {
  const [name,colour]=pair.split(':'), round=/^[+0-9]/.test(name);
  const label=({Yes:'✓ Yes',No:'× No'})[name] || name;
  add(name,[shape(round?'ellipse':'pill',0,0,round?(name==='+1'?44:36):Math.max(62,Math.ceil((label.length*9+25)/.86)),36,label,{stroke:colour,...(name==='Draft'?{dash:'dashed'}:{fill:colour,solid:true})})]);
}
section = 'Sticky notes';
for (const colour of ['yellow','pink','blue','green','orange','purple']) add(colour[0].toUpperCase()+colour.slice(1),[note(0,0,'',colour)]);
add('Wide',[note(0,0,'','yellow',240,120)]);
for (const [name,body,colour] of [['To do','Gather ideas','blue'],['Idea','Try a smaller pilot','yellow'],['Question','What could we simplify?','purple'],['Decision','Start with one team','green'],['Quote','“Leave room to explore.”','pink']]) {
  const rich=name==='To do'?[body,'Pick a favourite'].map(text=>({list:'check',runs:[{text}]})):[{style:'heading',runs:[{text:name}]},{runs:[{text:body}]}];
  add(name,[{...note(0,0,C.plainText(rich),colour,190,128),rich}]);
}
section = 'Diagrams';
const starters = [
    ['Flow', 'Start -> Step -> Check?\nCheck? -> Done'],
    ['Architecture', 'flowchart LR\n  A([Client]) -->|HTTP| B[API Gateway]\n  B --> C{Auth?}\n  C -->|ok| D[(Database)]\n  C -. deny .-> E([401])'],
    ['Auth subgraph', 'flowchart TD\n  subgraph Auth Service\n    A[Login] --> B{MFA?}\n    B -->|yes| C[Verify OTP]\n  end\n  C --> D([Session])'],
    ['Tree', 'Root\n  Left\n    Leaf A\n    Leaf B\n  Right'],
    ['Cycle', cycle],
    ['Pipeline', 'flowchart LR\n  A[/Input/] --> B[Transform] --> C[Validate] --> D[(Store)]'],
    ['Decision', 'flowchart TD\n  A[Request] --> B{Cached?}\n  B -->|hit| C([Return])\n  B -->|miss| D[(Origin)] --> C']
  ];
function diagram(name,source) {
  const parsed=C.mermaid(source), style={stroke:'ink',width:1,size:16,rough:0,font:'sans'};
  add(name,parsed ? C.mermaidElements(parsed,style,1,{x:0,y:0}) : C.flowElements(C.flow(source),style,1,{x:0,y:0}));
}
// four steps round a loop, each arrow bound to its steps
function cycle() {
  const steps=['Plan','Build','Measure','Learn'].map((t,i)=>{const a=-Math.PI/2+i*Math.PI/2;return shape('pill',Math.cos(a)*150-58,Math.sin(a)*92-22,116,44,t,{fill:'blue'});});
  return C.rebind([...steps.map((s,i)=>link(s,steps[(i+1)%4])),...steps]);
}
for (const [name,source] of starters) typeof source==='function' ? add(name,source()) : diagram(name,source);
diagram('Sequence diagram','sequenceDiagram\n  Client->>Desk: Request slot\n  Desk-->>Client: Confirm time');
diagram('ER diagram','erDiagram\n  PROJECT ||--o{ TASK : contains\n  PROJECT {\n    string name\n    date due\n  }\n  TASK {\n    string title\n    bool done\n  }');
add('State machine',(()=>{
  const state=(x,y,t)=>shape('rect',x,y,112,44,t,{round:true,fill:'blue'});
  const start=shape('ellipse',0,13,18,18,'',{fill:'ink',solid:true}), idle=state(58,0,'Idle'), run=state(210,0,'Running'), end=state(362,0,'Finished'), pause=state(210,112,'Paused');
  return C.rebind([link(start,idle),link(idle,run),link(run,end),link(run,pause,{pa:[.3,1],pb:[.3,0]}),link(pause,run,{pa:[.7,0],pb:[.7,1]}),start,idle,run,end,pause]);
})());
diagram('Org chart','Studio\n  Research\n    Field team\n  Design\n    Workshop');
for(const count of [2,3]) add('Venn ('+(count===2?'two':'three')+' circles)',[circle(0,0,148,'Learn','blue'),circle(90,0,148,'Make','teal'),...(count===3?[circle(45,94,148,'Share','purple')]:[])]);
for(const name of ['Funnel','Pyramid']) add(name,['Explore','Review','Choose'].map((text,i)=>{const j=name==='Funnel'?i:2-i;return rect(j*34,i*46,240-j*68,40,text,['blue','teal','green'][i]);}));
add('Swimlanes',(()=>{
  const steps=['Submit brief','Check scope','Hand over'].map((t,i)=>rect(16+i*155,i*110+18,128,48,t,'blue')), down={route:'elbow',pa:[.5,1],pb:[.5,0]};
  return C.rebind([...['Request','Review','Delivery'].map((t,i)=>frame(0,i*110,470,84,t)),link(steps[0],steps[1],down),link(steps[1],steps[2],down),...steps]);
})());
add('Fishbone',[line([0,72,430,72],'arrow'),...['People','Process','Tools','Materials'].flatMap((t,i)=>{const x=76+Math.floor(i/2)*148,y=i%2?144:0;return [line([x,y,x+56,72]),words(x-60,y,96,t)];})]);
const matrix=(titles)=>titles.map((t,i)=>rect(i%2*158,Math.floor(i/2)*90,154,86,t,['green','blue','yellow','muted'][i]));
add('Quadrant chart',matrix(['Build now','Explore','Maintain','Revisit']));
add('Network',[line([70,56,70,100]),line([70,100,206,100]),line([206,100,206,138]),shape('cloud',0,0,140,64,'Clients'),rect(10,100,120,54,'Server'),shape('cylinder',146,138,120,70,'Store')]);
add('Class',[rect(0,0,200,40,'Reservation','blue'),rect(0,40,200,56,'date · Date'),rect(0,96,200,52,'confirm()')]);

section='Planning';
function columns(name,titles,samples,cols=titles.length) {
  add(name,titles.flatMap((t,i)=>{const x=i%cols*174,y=Math.floor(i/cols)*154;return [frame(x,y,162,122,t),note(x+12,y+16,samples[i],['yellow','blue','green'][i%3],138,90)];}));
}
columns('Kanban',['To do','Doing','Done'],['Draft brief','Test layout','Agree scope']);
columns('Retro',['Went well','To improve','Actions'],['Fast feedback','Clearer handover','Pair on review']);
columns('SWOT',['Strengths','Weaknesses','Opportunities','Threats'],['Shared skills','Limited time','New audience','Late supplies'],2);
add('Priority matrix',matrix(['Important / urgent','Important / later','Routine / urgent','Routine / later']));
columns('Now next later',['Now','Next','Later'],['Map the route','Trial a loop','Open the trail']);
add('Timeline',[line([24,15,440,15]),...['Brief','Sketch','Test','Refine','Launch'].flatMap((t,i)=>[circle(i*104+12,3,24,'','teal'),words(i*104,42,90,t)])]);
columns('Weekly plan','Mon Tue Wed Thu Fri Sat Sun'.split(' '),['Plan','Explore','Draft','Test','Review','Reflect','Reset']);
columns('Pros and cons',['Pros','Cons'],['Less travel','Longer setup']);
columns('Meeting notes',['Agenda','Notes','Actions'],['Pilot scope','One route first','Set a date']);
add('User journey',['Discover','Explore','Choose','Try','Return'].flatMap((t,i)=>[rect(i*124,0,120,48,t,'blue'),rect(i*124,54,120,50,['Curious','Interested','Unsure','Hopeful','Pleased'][i])]));
diagram('Goals','Open the trail\n  Map three routes\n  Test two walks\n  Collect ten reviews');
const branches = ['Place','People','Time','Materials','Activities','Follow-up'].map((label,i)=>{
  const angle=i*Math.PI/3;
  return shape('pill',Math.cos(angle)*216-66,Math.sin(angle)*112-22,132,44,label,{fill:'teal'});
});
const hub = shape('ellipse',-70,-36,140,72,'Workshop',{fill:'blue'});
const spokes = branches.map(branch=>({...line([0,0,branch.x+66,branch.y+22]),a:hub.id,b:branch.id}));
add('Mind map',C.rebind([...spokes,hub,...branches]));
add('Brainstorm',[words(160,105,230,'What makes a good visit?'),...['A warm welcome','A clear map','Space to pause','A way back'].map((t,i)=>note(i%2*336,Math.floor(i/2)*152,t))]);
function table(rows,widths) {return rows.flatMap((row,r)=>row.map((t,c)=>rect(widths.slice(0,c).reduce((a,b)=>a+b,0),r*40,widths[c],40,t,r===0?'blue':null)));}
add('Decision log',table([['Topic','Decision','Review'],['Route','Trial loop','Friday'],['Signs','Use arrows','Monday']],[116,156,102]));

section='Wireframes';
const field=(y,t)=>rect(16,y,208,40,t);
const button=(x,y,t)=>shape('pill',x,y,116,38,t,{fill:'blue'});
add('Browser window',[rect(0,0,340,210),rect(0,0,340,36,'Workspace','muted'),rect(16,54,76,138,'Menu'),rect(108,54,216,138,'Overview')]);
add('Phone screen',[shape('rect',0,0,176,308,'',{round:true}),words(18,26,140,'My collection'),rect(16,68,144,106,'Preview','muted'),rect(16,188,144,42,'Details'),button(30,250,'Open')]);
add('Button',[button(0,0,'Continue')]);
add('Secondary button',[shape('pill',0,0,116,38,'Cancel')]);
add('Text field',[field(0,'Your title')]);
add('Search bar',[shape('pill',0,0,240,40,'⌕   Search')]);
for(const [name,type] of [['Check boxes','rect'],['Radio buttons','ellipse']]) add(name,['Weekly','Monthly'].flatMap((t,i)=>[shape(type,0,i*34,22,22,i?'':'✓'),words(34,i*34,108,t)]));
add('Toggle',[shape('pill',0,0,62,32,'',{fill:'green'}),circle(32,3,26,'','green')]);
add('Dropdown',[field(0,'Choose a region    ▾')]);
add('Card',[rect(0,0,220,174),rect(12,12,196,74,'Preview','muted'),words(16,100,188,'Trail guide'),words(16,132,188,'Three short walks')]);
add('Nav bar',[rect(0,0,400,48,'','muted'),...['Studio','Browse','Saved','Account'].map((t,i)=>words(18+i*98,14,86,t))]);
add('Tab bar',table([['Overview','Activity','Files']],[112,96,80]));
add('Sidebar',[rect(0,0,142,188),...['Workspace','Overview','Saved','Archive'].map((t,i)=>words(14,12+40*i,116,t))]);
add('Modal dialog',[rect(0,0,280,148),words(16,16,244,'Save changes?'),words(16,50,248,'Keep this version.'),button(148,92,'Save'),shape('pill',16,92,116,38,'Cancel')]);
add('Table',table([['Item','State'],['Outline','Ready'],['Draft','In review']],[138,108]));
add('Image placeholder',[rect(0,0,168,104),line([0,0,168,104]),line([0,104,168,0])]);
add('Avatar',[circle(0,0,56,'AL','muted')]);
add('Slider',[line([0,10,184,10]),circle(110,0,20,'','blue')]);
add('Pagination',table([['‹','1','2','3','›']],[32,32,32,32,32]));
add('Form',[words(16,0,200,'Project'),field(28,'Trail guide'),words(16,84,200,'Region'),field(112,'North coast'),button(16,168,'Create')]);
add('Chart',[line([0,0,0,132,204,132]),...[64,96,78,120].map((h,i)=>rect(i*46+12,132-h,30,h,'','blue'))]);
add('Alert',[rect(0,0,260,52,'⚠   Review your changes','orange')]);
function object(name,parts,tags=[]) {
  const g=C.id();
  add(name,parts.map(part=>({...part,g})),tags);
  kits.at(-1).grouped=true;
}
function figure(x=0,pose='Standing') {
  const arms={
    Waving:[-24,52,16,24,28,8], 'Pointing right':[-24,52,20,36,36,36],
    'Pointing left':[-36,36,-20,36,24,52], 'Shake right':[-24,52,20,48,36,44], 'Shake left':[-36,44,-20,48,24,52], 'Arms up':[-28,8,-16,24,16,24,28,8],
    Thinking:[-16,56,20,48,8,24], Shrugging:[-32,32,-20,44,20,44,32,32],
    Running:[-28,32,-16,48,16,44,32,32], Sitting:[-12,56,16,48,32,48],
    'Carrying a box':[-16,48,-12,56,16,56,20,48]
  };
  const path=p=>line(p.map((v,i)=>i%2?v:x+v));
  const arm=arms[pose] || [-24,52,24,52], split=pose==='Pointing left'||pose==='Shake left'||pose==='Carrying a box'||arm.length===8?4:2;
  const legs=pose==='Sitting'?[28,100,28,72,0,68,40,64,48,88]:pose==='Running'?[-36,76,-16,84,0,68,20,76,32,100]:pose==='Walking'?[-32,100,-12,84,0,68,28,100]:[-20,104,0,68,20,104];
  return [circle(x-12,0,24,''),path([0,24,0,68]),path([...arm.slice(0,split),0,36,...arm.slice(split)]),path(legs)].map(e=>({...e,width:2}));
}
section='People';
for(const name of 'Standing|Waving|Pointing right|Pointing left|Arms up|Thinking|Shrugging|Walking|Running|Sitting|At a desk|Presenting|Holding a sign|Carrying a box|Handshake|Talking|Team of three|User|Customer|Admin|Developer'.split('|')) {
  const parts=figure(0,({'At a desk':'Sitting',Presenting:'Pointing right',Handshake:'Shake right','Holding a sign':'Arms up'})[name]||name);
  if(name==='At a desk') parts.push(line([32,56,96,56,96,104]),line([44,52,64,52,72,32]));
  if(name==='Presenting') parts.push(rect(44,0,80,56,'Plan','blue'),line([84,56,84,92]));
  if(name==='Holding a sign') parts.push(line([-28,8,-28,-8]),line([28,8,28,-8]),rect(-40,-44,80,36,'Hello','yellow'));
  if(name==='Carrying a box') parts.push(rect(-20,32,40,20,'','orange'));
  if(name==='Handshake') parts.push(...figure(72,'Shake left'));
  if(name==='Talking') parts.push(...figure(84),shape('pill',-20,-40,48,28,'Hi'),shape('pill',60,-44,56,28,'Hey'));
  if(name==='Team of three') parts.push(...figure(-60),...figure(60));
  if(['User','Customer','Admin','Developer'].includes(name)) parts.push(rect(-52,116,104,32,name,'blue'));
  object(name,parts.map(e=>({...e,width:2})),['person','stickman','actor']);
}
function network(nodes,edges) {
  return C.rebind([...edges.map(([a,b,extra])=>link(nodes[a],nodes[b],extra)),...nodes]);
}
function flow(labels) {
  const nodes=labels.map((t,i)=>rect(i*164,0,132,48,t,i===0?'blue':i===labels.length-1?'green':'teal'));
  return network(nodes,nodes.slice(1).map((_,i)=>[i,i+1]));
}
section='Explain';
for(const [name,side] of [['Speech bubble (tail left)',-1],['Speech bubble (tail right)',1]]) {
  const x=side<0?24:100;
  object(name,[line([x,48,x+side*12,68,x+20,48]),shape('pill',0,0,144,52,'Hello','blue')],['chat']);
}
object('Thought bubble',[shape('cloud',0,0,160,84,'What if?'),circle(12,80,12,''),circle(0,96,8,'')]);
object('Callout with arrow',[rect(48,0,128,40,'Look here','yellow'),line([64,40,0,80],'arrow')]);
for(const [name,title,body,color] of [['Tip','Tip','Save a copy','green'],['Warning','Warning','Check the input','orange'],['Info','Info','Read the notes','blue'],['Code block','Example','return x + 1','muted'],['Formula box','Formula','y = mx + b','purple']])
  object(name,[rect(0,0,176,36,title,color),{...rect(0,36,176,48,body),font:name==='Code block'?'mono':'sans'}]);
object('Numbered steps',network([0,1,2].map(i=>circle(i*80,0,44,String(i+1),'blue')),[[0,1],[1,2]]));
const arrow=(p,extra={})=>({...line(p,'arrow'),...extra});
for(const [name,parts] of [
  ['Curved arrow',[arrow([0,60,48,8,112,36],{route:'curve'})]],['Double arrow',[arrow([0,0,120,0],{ha:'arrow'})]],
  ['Dashed arrow',[arrow([0,0,120,0],{dash:'dashed'})]],['Labelled arrow',[arrow([0,32,120,32]),words(32,0,80,'Next')]],
  ['Bracket (left)',[line([16,0,0,0,0,80,16,80])]],['Bracket (right)',[line([0,0,16,0,16,80,0,80])]],['Bracket (top)',[line([0,16,0,0,112,0,112,16])]],
  ['Highlight box',[{...rect(0,0,144,72,'','yellow'),dash:'dashed'}]],['Compare',table([['Option A','Option B'],['Fast','Flexible']],[112,112])],
  ['Legend',['Input','Process','Output'].flatMap((t,i)=>[circle(0,i*32,20,'',['blue','teal','green'][i]),words(32,i*32,88,t)])],
  ['Axes',[arrow([0,104,0,0]),arrow([0,104,144,104])]],['Bar chart',[line([0,0,0,104,160,104]),...[32,72,52,92].map((h,i)=>rect(12+i*36,104-h,24,h,'','blue'))]],
  ['Line chart',[line([0,0,0,104,160,104]),{...line([8,88,48,48,84,64,144,16]),stroke:'blue'}]],
  ['Pie chart',[circle(0,0,96,'','teal'),line([48,0,48,48,92,68]),line([48,48,12,80])]],
  ['Number line',[arrow([0,0,180,0]),...[0,1,2,3].flatMap(i=>[line([12+i*48,-4,12+i*48,8]),words(8+i*48,12,24,String(i))])]],
  ['Zoom in',[line([24,12,88,0]),line([24,36,88,64]),circle(0,12,28,''),circle(64,-4,72,'×3','blue')]],
  ['Dimension line',[arrow([0,0,120,0],{ha:'bar',hb:'bar'}),words(36,-32,80,'12 cm')]]
]) object(name,parts);
for(const [name,labels] of [['Before and after',['Before','After']],['Cause and effect',['Cause','Effect']],['Problem and solution',['Problem','Solution']],['Input process output',['Input','Process','Output']]]) add(name,flow(labels));
section='Data structures';
const cells=(values,x=0,y=0,w=48)=>values.map((v,i)=>rect(x+i*w,y,w,40,String(v),i%2?'teal':'blue'));
const indexed=values=>[...cells(values),...values.map((_,i)=>words(i*48+16,44,32,String(i)))];
const ptr=label=>[words(0,0,96,label),arrow([0,32,80,32])];
const node=(x,y,v)=>circle(x,y,48,String(v),'blue');
const ll=(x,value,double=false)=>double?cells(['•',value,'•'],x):cells([value,'•'],x);
for(const [name,parts] of [
  ['Array cell',cells([7])],['Index label',[words(0,0,40,'[0]')]],['Linked list node',ll(0,7)],['Doubly linked node',ll(0,7,true)],['Null',[words(0,0,40,'∅')]],
  ...['Pointer','Head pointer','Tail pointer'].map((name,i)=>[name,ptr(['ptr','head','tail'][i])]),
  ['Tree node',[node(0,0,8)]],['Graph node',[node(0,0,'A')]],['Edge',[line([0,0,96,0])]],['Directed edge',[arrow([0,0,96,0])]],['Weighted edge',[line([0,32,96,32]),words(40,0,32,'4')]],
  ['Stack slot',[rect(0,0,128,40,'value','blue')]],['Key–value pair',cells(['key','value'],0,0,72)],['Hash bucket',cells(['[0]','•'])],['Bit',cells([1])],['Byte',cells([1,0,1,1,0,0,1,0])],['Variable',cells(['count',12],0,0,80)],['Memory row',cells(['0x10',42],0,0,80)]
]) object(name,parts,name.includes('linked')||name.includes('Linked')?['ll']:[]);
add('Array',indexed([2,4,6,8,10]));
add('Matrix',[0,1,2].flatMap(r=>cells([r*3+1,r*3+2,r*3+3],0,r*40)));
add('String',indexed(['h','e','l','l','o']));
for(const double of [false,true]) {
  const groups=[4,8,12].map((v,i)=>ll(i*(double?208:160),v,double)), end=rect(3*(double?208:160),0,48,40,'∅');
  const links=groups.flatMap((group,i)=>{
    const next=groups[i+1]?.[0]||end;
    return [link(group.at(-1),next,{pa:[1,.32],pb:[0,.32]}),...(double&&i<2?[link(next,group.at(-1),{pa:[0,.72],pb:[1,.72]})]:[])];
  });
  add(double?'Doubly linked list':'Singly linked list',C.rebind([...links,...groups.flat(),end]),['ll']);
}
const slots=labels=>labels.map((t,i)=>rect(0,i*40,144,40,t,i===0?'teal':'blue'));
add('Stack',[...slots(['12','8','4']),words(-100,8,92,'top →'),words(156,8,128,'↓ push   ↑ pop')]);
add('Queue',[...cells([4,8,12]),words(0,-32,144,'front       rear'),words(-100,8,96,'dequeue ←'),words(152,8,112,'← enqueue')]);
const radial=(labels,rx,ry)=>labels.map((t,i)=>node(Math.round(Math.cos(i*2*Math.PI/labels.length)*rx/4)*4,Math.round(Math.sin(i*2*Math.PI/labels.length)*ry/4)*4,t));
add('Circular buffer',network(radial([0,1,2,3,4,5],100,80),Array.from({length:6},(_,i)=>[i,(i+1)%6])));
function tree(labels) {
  const coords=[[144,0],[64,84],[224,84],[24,168],[104,168],[184,168],[264,168]];
  return network(labels.map((t,i)=>node(...coords[i],t)),labels.slice(1).map((_,i)=>[Math.floor(i/2),i+1]));
}
for(const [name,labels] of [['Binary tree','ABCDEFG'],['Binary search tree','4261357'],['Heap','1234756'],['Trie',['ε','c','d','ca','cu','da','do']],['Recursion tree',['4','3','2','2','1','1','0']]]) add(name,[...tree([...labels]),...(name==='Heap'?cells([...labels],0,248):[])]);
for(const name of ['Graph','Directed graph','Weighted graph']) {
  const nodes=radial(['A','B','C','D'],100,80);
  const edges=[[0,1],[1,2],[2,3],[3,0],[2,0]].map(([a,b],i)=>link(nodes[a],nodes[b],{type:name==='Directed graph'?'arrow':'line',...(name==='Weighted graph'?{text:String(i+1),size:16}:{})}));
  add(name,C.rebind([...edges,...nodes]));
}
for(const [name,rows] of [['Hash table',[['[0]','Ada','Lin'],['[1]','Max'],['[2]','Jo','Al']]],['Adjacency list',[['A','B','C'],['B','C'],['C','A']]]]) add(name,rows.flatMap((row,r)=>flow(row).map(e=>C.translate(e,0,r*72))));
add('Adjacency matrix',table([['','A','B','C'],['A','0','1','1'],['B','0','0','1'],['C','1','0','0']],[48,48,48,48]));
add('Call stack',slots(['parse()','read()','main()']));
add('Stack and heap memory',network([rect(0,0,120,48,'ref','blue'),rect(192,0,120,48,'Object','teal')],[[0,1]]).concat(words(0,-32,120,'Stack'),words(192,-32,120,'Heap')));
for(const [name,extra] of [['Two pointers',[words(16,-32,40,'i ↓'),words(204,-32,40,'j ↓')]],['Sliding window',[line([48,-8,48,-24,192,-24,192,-8])]],['Swap step',[arrow([72,-8,72,-32,168,-32,168,-8],{ha:'arrow'})]]]) {
  const row=indexed([2,5,8,4,9]); if(name==='Swap step') row[1].fill=row[3].fill='yellow'; add(name,[...row,...extra]);
}
section='Architecture';
const components=[
  ['Browser client','rect','www'],['Mobile client','pill','•••'],['Laptop','rect','>_'],['User','actor'],['Server','rect','▤'],['Service','hexagon','S'],['API gateway','diamond','API'],['Load balancer','hexagon','⇄'],['Database','cylinder','DB'],['Read replica','cylinder','R'],['Cache','cylinder','K:V'],['Queue','rect','→ ▫ ▫ ▫'],['Stream','rect','P0 | P1'],['Object storage','cylinder','OBJ'],['File','document','TXT'],['CDN','cloud','CDN'],['Cloud','cloud',''],['Firewall','rect','▦'],['Auth','diamond','ID'],['Worker','hexagon','W'],['Scheduler','ellipse','◷'],['Function','pill','ƒ(x)'],['Container','rect','[ app ]'],['Cluster','frame','Cluster'],['Region','frame','Region'],['External service','cloud','EXT'],['Webhook','hexagon','POST'],['DNS','ellipse','DNS'],['Email service','document','@'],['Monitoring','rect','∿'],['Logs','document','≡'],['Search index','cylinder','A–Z'],['Model','hexagon','ƒ'],['Secrets','pill','••••']
];
const devices={
  'Browser client':[rect(16,0,112,72,'','blue'),line([16,16,128,16]),line([24,8,40,8]),rect(28,28,24,32),line([64,32,112,32]),line([64,44,100,44])],
  'Mobile client':[shape('rect',48,-12,48,88,'',{round:true,fill:'blue'}),line([60,0,84,0]),line([64,64,80,64])],
  Laptop:[rect(28,4,88,56,'','blue'),line([28,60,12,72,132,72,116,60,28,60])],
  Server:[0,1,2].flatMap(i=>[rect(24,24*i,96,24,'','blue'),circle(32,8+24*i,8,'','teal'),line([56,12+24*i,108,12+24*i])]),
  Firewall:[0,1,2].flatMap(i=>[rect(24,24*i,96,24,'','orange'),...((i%2)?[72]:[48,96]).map(x=>line([x,24*i,x,24*i+24]))]),
  Monitoring:[rect(16,0,112,64,'','blue'),line([24,40,48,40,56,28,64,48,80,12,88,36,120,36])],
  Stream:[0,1].flatMap(i=>[rect(16,32*i,112,32,'','teal'),...Array.from({length:3},(_,j)=>rect(32+j*28,8+32*i,16,16,'','blue'))]),
  'Load balancer':[line([20,32,56,32,80,8,120,8],'arrow'),line([56,32,120,32],'arrow'),line([56,32,80,56,120,56],'arrow')],
  Scheduler:[circle(40,0,64,'','blue'),line([72,12,72,32,92,44])],
  'Email service':[rect(20,4,104,64,'','blue'),line([20,4,72,44,124,4])],
  Logs:[shape('document',32,-4,80,76,'',{fill:'blue'}),...[12,24,36].map(y=>line([48,y,96,y]))],
  Model:[...network([node(0,0,'x'),node(0,72,'y'),node(96,36,'ƒ')],[[0,2],[1,2]])]
};
for(const [name,type,mark] of components) {
  const parts=type==='actor'?[...figure(72),rect(0,116,144,32,name,'blue')]:type==='frame'?[{...frame(0,0,160,100,name),...(name==='Region'?{dash:'dashed'}:{})}]:[shape(type,24,0,96,64,mark,{fill:type==='cylinder'?'teal':'blue'}),rect(-16,76,176,40,name)];
  if(devices[name]) {
    const symbol=devices[name], b=C.union(symbol);
    object(name,[...symbol,rect(b.x+b.w/2-88,b.y+b.h+12,176,40,name)],name==='Load balancer'?['lb']:[]);
    continue;
  }
  object(name,parts,({Database:['db','sql'], 'Read replica':['db'], 'Load balancer':['lb'],User:['person','stickman']})[name]||[]);
}
// Columns represent successive tiers. Balanced rows leave room for fan-out and fan-in.
function tiers(name,columns,edges) {
  const nodes=columns.flatMap((col,x)=>col.map((t,y)=>shape(/store|database|replica|shard|warehouse/i.test(t)?'cylinder':'rect',x*220,(y-(col.length-1)/2)*112,152,64,t,{fill:x%2?'teal':'blue'})));
  add(name,network(nodes,edges));
}
tiers('Three-tier web app',[['Browser'],['Service'],['Database']],[[0,1],[1,2]]);
tiers('Microservices',[['Gateway'],['Orders','Accounts','Billing'],['Order store','User store','Ledger store','Queue']],[[0,1],[0,2],[0,3],[1,4],[2,5],[3,6],[3,7]]);
tiers('Event pipeline',[['Producer'],['Queue'],['Analytics','Notifier']],[[0,1],[1,2],[1,3]]);
tiers('Request and response',[['Client'],['Service']],[[0,1,{pa:[1,.25],pb:[0,.25]}],[1,0,{pa:[0,.75],pb:[1,.75]}]]);
tiers('Cache-aside',[['Client'],['Service'],['Cache','Database']],[[0,1],[1,2],[1,3]]);
tiers('Publish and subscribe',[['Publisher'],['Topic'],['Subscriber A','Subscriber B']],[[0,1],[1,2],[1,3]]);
tiers('Primary and replicas',[['Primary store'],['Replica A','Replica B']],[[0,1],[0,2]]);
tiers('Sharding',[['Router'],['Shard 0','Shard 1','Shard 2']],[[0,1],[0,2],[0,3]]);
actorDiagram('System context',[rect(128,108,144,52,'System','teal'),rect(356,48,144,52,'Payments'),rect(356,168,144,52,'Email')],[[0,1],[1,2],[1,3]]);
tiers('Two regions',[['DNS'],['Region A','Region B'],['Store A','Store B']],[[0,1],[0,2],[1,3],[2,4]]);
for(const [name,labels] of [['CI/CD pipeline',['Commit','Build','Test','Deploy']],['CDN and origin',['Browser','CDN','Origin']],['Layers',['Presentation','Logic','Data']],['ETL pipeline',['Extract','Transform','Load']]]) add(name,flow(labels));
section='Diagrams';
function actorDiagram(name,targets,edges) {
  const actor=figure(0), anchor=rect(-40,116,80,36,'User','blue');
  add(name,[...actor,...network([anchor,...targets],edges)]);
}
actorDiagram('Use case',[shape('ellipse',144,44,160,64,'Browse'),shape('ellipse',144,164,160,64,'Order')],[[0,1],[0,2]]);
tiers('Decision tree',[['Ready?'],['Ship','Revise']],[[0,1],[0,2]]);
add('Flow with a loop',network([rect(0,0,112,48,'Draft'),rect(184,0,112,48,'Review'),rect(184,112,112,48,'Revise'),rect(368,0,112,48,'Ship')],[[0,1],[1,2],[2,0],[1,3]]));
tiers('Data flow',[['Source A','Source B'],['Process'],['Store']],[[0,2],[1,2],[2,3]]);
add('Gantt',[...table([['Task','M','T','W','T','F'],['Plan','','','','',''],['Build','','','','',''],['Test','','','','','']],[80,40,40,40,40,40]),rect(84,52,72,16,'','blue'),rect(124,92,112,16,'','teal'),rect(204,132,72,16,'','green')]);
tiers('Class inheritance',[['Circle','Square'],['Shape']],[[0,2,{hb:'triangle_outline'}],[1,2,{hb:'triangle_outline'}]]);
diagram('Sequence with three actors','sequenceDiagram\n  Client->>API: Request\n  API->>Store: Read\n  Store-->>API: Result\n  API-->>Client: Reply');
add('Star network',network([node(0,0,'Hub'),...radial(['A','B','C','D','E','F'],144,108)],Array.from({length:6},(_,i)=>[0,i+1])));
if(typeof module==='object') module.exports=kits; else root.EpochDrawKits=kits;
})(globalThis);
