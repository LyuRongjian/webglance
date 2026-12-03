#pragma once

static const char kIdlLayerJS[] = R"IDLJS(
(function (g) {
  var I = [["HTMLAllCollection",null,[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","namedItem","getter",1,0],["o","item","",0,0]],"html.idl"],["HTMLFormControlsCollection","HTMLCollection",[["o","namedItem","getter",1,0]],"html.idl"],["RadioNodeList","NodeList",[["a","value","DOMString",0,0]],"html.idl"],["HTMLOptionsCollection","HTMLCollection",[["a","length","unsigned long",0,0],["o","","setter",2,0],["o","add","",1,0],["o","remove","",1,0],["a","selectedIndex","long",0,0]],"html.idl"],["DOMStringList",null,[["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","contains","",1,0]],"html.idl"],["Document","Node",[["o","parseHTMLUnsafe","static",1,0],["o","parseHTML","static",1,0],["a","location","Location?",1,0],["a","domain","USVString",0,0],["a","referrer","USVString",1,0],["a","cookie","USVString",0,0],["a","lastModified","DOMString",1,0],["a","readyState","DocumentReadyState",1,0],["o","","getter",1,0],["a","title","DOMString",0,0],["a","dir","DOMString",0,0],["a","body","HTMLElement?",0,0],["a","head","HTMLHeadElement?",1,0],["a","images","HTMLCollection",1,0],["a","embeds","HTMLCollection",1,0],["a","plugins","HTMLCollection",1,0],["a","links","HTMLCollection",1,0],["a","forms","HTMLCollection",1,0],["a","scripts","HTMLCollection",1,0],["o","getElementsByName","",1,0],["a","currentScript","HTMLOrSVGScriptElement?",1,0],["o","open","",0,0],["o","open","",3,0],["o","close","",0,0],["o","write","",0,0],["o","writeln","",0,0],["a","defaultView","WindowProxy?",1,0],["o","hasFocus","",0,0],["a","designMode","DOMString",0,0],["o","execCommand","",1,0],["o","queryCommandEnabled","",1,0],["o","queryCommandIndeterm","",1,0],["o","queryCommandState","",1,0],["o","queryCommandSupported","",1,0],["o","queryCommandValue","",1,0],["a","hidden","boolean",1,0],["a","visibilityState","DocumentVisibilityState",1,0],["a","onreadystatechange","EventHandler",0,0],["a","onvisibilitychange","EventHandler",0,0],["a","fgColor","DOMString",0,0],["a","linkColor","DOMString",0,0],["a","vlinkColor","DOMString",0,0],["a","alinkColor","DOMString",0,0],["a","bgColor","DOMString",0,0],["a","anchors","HTMLCollection",1,0],["a","applets","HTMLCollection",1,0],["o","clear","",0,0],["o","captureEvents","",0,0],["o","releaseEvents","",0,0],["a","all","HTMLAllCollection",1,0],["a","implementation","DOMImplementation",1,0],["a","URL","USVString",1,0],["a","documentURI","USVString",1,0],["a","compatMode","DOMString",1,0],["a","characterSet","DOMString",1,0],["a","charset","DOMString",1,0],["a","inputEncoding","DOMString",1,0],["a","contentType","DOMString",1,0],["a","doctype","DocumentType?",1,0],["a","documentElement","Element?",1,0],["o","getElementsByTagName","",1,0],["o","getElementsByTagNameNS","",2,0],["o","getElementsByClassName","",1,0],["o","createElement","",1,0],["o","createElementNS","",2,0],["o","createDocumentFragment","",0,0],["o","createTextNode","",1,0],["o","createCDATASection","",1,0],["o","createComment","",1,0],["o","createProcessingInstruction","",2,0],["o","importNode","",1,0],["o","adoptNode","",1,0],["o","createAttribute","",1,0],["o","createAttributeNS","",2,0],["o","createEvent","",1,0],["o","createRange","",0,0],["o","createNodeIterator","",1,0],["o","createTreeWalker","",1,0],["a","rootElement","SVGSVGElement?",1,0],["a","onabort","EventHandler",0,0],["a","onauxclick","EventHandler",0,0],["a","onbeforeinput","EventHandler",0,0],["a","onbeforematch","EventHandler",0,0],["a","onbeforetoggle","EventHandler",0,0],["a","onblur","EventHandler",0,0],["a","oncancel","EventHandler",0,0],["a","oncanplay","EventHandler",0,0],["a","oncanplaythrough","EventHandler",0,0],["a","onchange","EventHandler",0,0],["a","onclick","EventHandler",0,0],["a","onclose","EventHandler",0,0],["a","oncommand","EventHandler",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextmenu","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0],["a","oncopy","EventHandler",0,0],["a","oncuechange","EventHandler",0,0],["a","oncut","EventHandler",0,0],["a","ondblclick","EventHandler",0,0],["a","ondrag","EventHandler",0,0],["a","ondragend","EventHandler",0,0],["a","ondragenter","EventHandler",0,0],["a","ondragleave","EventHandler",0,0],["a","ondragover","EventHandler",0,0],["a","ondragstart","EventHandler",0,0],["a","ondrop","EventHandler",0,0],["a","ondurationchange","EventHandler",0,0],["a","onemptied","EventHandler",0,0],["a","onended","EventHandler",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onfocus","EventHandler",0,0],["a","onformdata","EventHandler",0,0],["a","oninput","EventHandler",0,0],["a","oninvalid","EventHandler",0,0],["a","onkeydown","EventHandler",0,0],["a","onkeypress","EventHandler",0,0],["a","onkeyup","EventHandler",0,0],["a","onload","EventHandler",0,0],["a","onloadeddata","EventHandler",0,0],["a","onloadedmetadata","EventHandler",0,0],["a","onloadstart","EventHandler",0,0],["a","onmousedown","EventHandler",0,0],["a","onmouseenter","EventHandler",0,0],["a","onmouseleave","EventHandler",0,0],["a","onmousemove","EventHandler",0,0],["a","onmouseout","EventHandler",0,0],["a","onmouseover","EventHandler",0,0],["a","onmouseup","EventHandler",0,0],["a","onpaste","EventHandler",0,0],["a","onpause","EventHandler",0,0],["a","onplay","EventHandler",0,0],["a","onplaying","EventHandler",0,0],["a","onprogress","EventHandler",0,0],["a","onratechange","EventHandler",0,0],["a","onreset","EventHandler",0,0],["a","onresize","EventHandler",0,0],["a","onscroll","EventHandler",0,0],["a","onscrollend","EventHandler",0,0],["a","onsecuritypolicyviolation","EventHandler",0,0],["a","onseeked","EventHandler",0,0],["a","onseeking","EventHandler",0,0],["a","onselect","EventHandler",0,0],["a","onslotchange","EventHandler",0,0],["a","onstalled","EventHandler",0,0],["a","onsubmit","EventHandler",0,0],["a","onsuspend","EventHandler",0,0],["a","ontimeupdate","EventHandler",0,0],["a","ontoggle","EventHandler",0,0],["a","onvolumechange","EventHandler",0,0],["a","onwaiting","EventHandler",0,0],["a","onwebkitanimationend","EventHandler",0,0],["a","onwebkitanimationiteration","EventHandler",0,0],["a","onwebkitanimationstart","EventHandler",0,0],["a","onwebkittransitionend","EventHandler",0,0],["a","onwheel","EventHandler",0,0],["o","getElementById","",1,0],["a","activeElement","Element?",1,0],["a","customElementRegistry","CustomElementRegistry?",1,0],["a","children","HTMLCollection",1,0],["a","firstElementChild","Element?",1,0],["a","lastElementChild","Element?",1,0],["a","childElementCount","unsigned long",1,0],["o","prepend","",0,0],["o","append","",0,0],["o","replaceChildren","",0,0],["o","moveBefore","",2,0],["o","querySelector","",1,0],["o","querySelectorAll","",1,0],["o","createExpression","",1,0],["o","createNSResolver","",1,0],["o","evaluate","",2,0]],"html.idl"],["HTMLElement","Element",[["a","title","DOMString",0,0],["a","lang","DOMString",0,0],["a","translate","boolean",0,0],["a","dir","DOMString",0,0],["a","hidden","boolean or unrestricted double or DOMString",0,0],["a","inert","boolean",0,0],["o","click","",0,0],["a","accessKey","DOMString",0,0],["a","accessKeyLabel","DOMString",1,0],["a","draggable","boolean",0,0],["a","spellcheck","boolean",0,0],["a","writingSuggestions","DOMString",0,0],["a","autocapitalize","DOMString",0,0],["a","autocorrect","boolean",0,0],["a","innerText","DOMString",0,0],["a","outerText","DOMString",0,0],["o","attachInternals","",0,0],["o","showPopover","",0,0],["o","hidePopover","",0,0],["o","togglePopover","",0,0],["a","popover","DOMString?",0,0],["a","headingOffset","unsigned long",0,0],["a","headingReset","boolean",0,0],["a","onabort","EventHandler",0,0],["a","onauxclick","EventHandler",0,0],["a","onbeforeinput","EventHandler",0,0],["a","onbeforematch","EventHandler",0,0],["a","onbeforetoggle","EventHandler",0,0],["a","onblur","EventHandler",0,0],["a","oncancel","EventHandler",0,0],["a","oncanplay","EventHandler",0,0],["a","oncanplaythrough","EventHandler",0,0],["a","onchange","EventHandler",0,0],["a","onclick","EventHandler",0,0],["a","onclose","EventHandler",0,0],["a","oncommand","EventHandler",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextmenu","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0],["a","oncopy","EventHandler",0,0],["a","oncuechange","EventHandler",0,0],["a","oncut","EventHandler",0,0],["a","ondblclick","EventHandler",0,0],["a","ondrag","EventHandler",0,0],["a","ondragend","EventHandler",0,0],["a","ondragenter","EventHandler",0,0],["a","ondragleave","EventHandler",0,0],["a","ondragover","EventHandler",0,0],["a","ondragstart","EventHandler",0,0],["a","ondrop","EventHandler",0,0],["a","ondurationchange","EventHandler",0,0],["a","onemptied","EventHandler",0,0],["a","onended","EventHandler",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onfocus","EventHandler",0,0],["a","onformdata","EventHandler",0,0],["a","oninput","EventHandler",0,0],["a","oninvalid","EventHandler",0,0],["a","onkeydown","EventHandler",0,0],["a","onkeypress","EventHandler",0,0],["a","onkeyup","EventHandler",0,0],["a","onload","EventHandler",0,0],["a","onloadeddata","EventHandler",0,0],["a","onloadedmetadata","EventHandler",0,0],["a","onloadstart","EventHandler",0,0],["a","onmousedown","EventHandler",0,0],["a","onmouseenter","EventHandler",0,0],["a","onmouseleave","EventHandler",0,0],["a","onmousemove","EventHandler",0,0],["a","onmouseout","EventHandler",0,0],["a","onmouseover","EventHandler",0,0],["a","onmouseup","EventHandler",0,0],["a","onpaste","EventHandler",0,0],["a","onpause","EventHandler",0,0],["a","onplay","EventHandler",0,0],["a","onplaying","EventHandler",0,0],["a","onprogress","EventHandler",0,0],["a","onratechange","EventHandler",0,0],["a","onreset","EventHandler",0,0],["a","onresize","EventHandler",0,0],["a","onscroll","EventHandler",0,0],["a","onscrollend","EventHandler",0,0],["a","onsecuritypolicyviolation","EventHandler",0,0],["a","onseeked","EventHandler",0,0],["a","onseeking","EventHandler",0,0],["a","onselect","EventHandler",0,0],["a","onslotchange","EventHandler",0,0],["a","onstalled","EventHandler",0,0],["a","onsubmit","EventHandler",0,0],["a","onsuspend","EventHandler",0,0],["a","ontimeupdate","EventHandler",0,0],["a","ontoggle","EventHandler",0,0],["a","onvolumechange","EventHandler",0,0],["a","onwaiting","EventHandler",0,0],["a","onwebkitanimationend","EventHandler",0,0],["a","onwebkitanimationiteration","EventHandler",0,0],["a","onwebkitanimationstart","EventHandler",0,0],["a","onwebkittransitionend","EventHandler",0,0],["a","onwheel","EventHandler",0,0],["a","contentEditable","DOMString",0,0],["a","enterKeyHint","DOMString",0,0],["a","isContentEditable","boolean",1,0],["a","inputMode","DOMString",0,0],["a","dataset","DOMStringMap",1,0],["a","nonce","DOMString",0,0],["a","autofocus","boolean",0,0],["a","tabIndex","long",0,0],["o","focus","",0,0],["o","blur","",0,0]],"html.idl"],["HTMLUnknownElement","HTMLElement",[],"html.idl"],["DOMStringMap",null,[["o","","getter",1,0],["o","","setter",2,0],["o","","deleter",1,0]],"html.idl"],["HTMLHtmlElement","HTMLElement",[["a","version","DOMString",0,0]],"html.idl"],["HTMLHeadElement","HTMLElement",[],"html.idl"],["HTMLTitleElement","HTMLElement",[["a","text","DOMString",0,0]],"html.idl"],["HTMLBaseElement","HTMLElement",[["a","href","USVString",0,0],["a","target","DOMString",0,0]],"html.idl"],["HTMLLinkElement","HTMLElement",[["a","href","USVString",0,0],["a","crossOrigin","DOMString?",0,0],["a","rel","DOMString",0,0],["a","as","DOMString",0,0],["a","relList","DOMTokenList",1,0],["a","media","DOMString",0,0],["a","integrity","DOMString",0,0],["a","hreflang","DOMString",0,0],["a","type","DOMString",0,0],["a","sizes","DOMTokenList",1,0],["a","imageSrcset","USVString",0,0],["a","imageSizes","DOMString",0,0],["a","referrerPolicy","DOMString",0,0],["a","blocking","DOMTokenList",1,0],["a","disabled","boolean",0,0],["a","fetchPriority","DOMString",0,0],["a","charset","DOMString",0,0],["a","rev","DOMString",0,0],["a","target","DOMString",0,0]],"html.idl"],["HTMLMetaElement","HTMLElement",[["a","name","DOMString",0,0],["a","httpEquiv","DOMString",0,0],["a","content","DOMString",0,0],["a","media","DOMString",0,0],["a","scheme","DOMString",0,0]],"html.idl"],["HTMLStyleElement","HTMLElement",[["a","disabled","boolean",0,0],["a","media","DOMString",0,0],["a","blocking","DOMTokenList",1,0],["a","type","DOMString",0,0]],"html.idl"],["HTMLBodyElement","HTMLElement",[["a","text","DOMString",0,0],["a","link","DOMString",0,0],["a","vLink","DOMString",0,0],["a","aLink","DOMString",0,0],["a","bgColor","DOMString",0,0],["a","background","DOMString",0,0],["a","onafterprint","EventHandler",0,0],["a","onbeforeprint","EventHandler",0,0],["a","onbeforeunload","OnBeforeUnloadEventHandler",0,0],["a","onhashchange","EventHandler",0,0],["a","onlanguagechange","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0],["a","onoffline","EventHandler",0,0],["a","ononline","EventHandler",0,0],["a","onpagehide","EventHandler",0,0],["a","onpagereveal","EventHandler",0,0],["a","onpageshow","EventHandler",0,0],["a","onpageswap","EventHandler",0,0],["a","onpopstate","EventHandler",0,0],["a","onrejectionhandled","EventHandler",0,0],["a","onstorage","EventHandler",0,0],["a","onunhandledrejection","EventHandler",0,0],["a","onunload","EventHandler",0,0]],"html.idl"],["HTMLHeadingElement","HTMLElement",[["a","align","DOMString",0,0]],"html.idl"],["HTMLParagraphElement","HTMLElement",[["a","align","DOMString",0,0]],"html.idl"],["HTMLHRElement","HTMLElement",[["a","align","DOMString",0,0],["a","color","DOMString",0,0],["a","noShade","boolean",0,0],["a","size","DOMString",0,0],["a","width","DOMString",0,0]],"html.idl"],["HTMLPreElement","HTMLElement",[["a","width","long",0,0]],"html.idl"],["HTMLQuoteElement","HTMLElement",[["a","cite","USVString",0,0]],"html.idl"],["HTMLOListElement","HTMLElement",[["a","reversed","boolean",0,0],["a","start","long",0,0],["a","type","DOMString",0,0],["a","compact","boolean",0,0]],"html.idl"],["HTMLUListElement","HTMLElement",[["a","compact","boolean",0,0],["a","type","DOMString",0,0]],"html.idl"],["HTMLMenuElement","HTMLElement",[["a","compact","boolean",0,0]],"html.idl"],["HTMLLIElement","HTMLElement",[["a","value","long",0,0],["a","type","DOMString",0,0]],"html.idl"],["HTMLDListElement","HTMLElement",[["a","compact","boolean",0,0]],"html.idl"],["HTMLDivElement","HTMLElement",[["a","align","DOMString",0,0]],"html.idl"],["HTMLAnchorElement","HTMLElement",[["a","download","DOMString",0,0],["a","ping","USVString",0,0],["a","rel","DOMString",0,0],["a","relList","DOMTokenList",1,0],["a","text","DOMString",0,0],["a","referrerPolicy","DOMString",0,0],["a","coords","DOMString",0,0],["a","charset","DOMString",0,0],["a","name","DOMString",0,0],["a","rev","DOMString",0,0],["a","shape","DOMString",0,0],["a","origin","USVString",1,0],["a","protocol","USVString",0,0],["a","username","USVString",0,0],["a","password","USVString",0,0],["a","host","USVString",0,0],["a","hostname","USVString",0,0],["a","port","USVString",0,0],["a","pathname","USVString",0,0],["a","search","USVString",0,0],["a","hash","USVString",0,0],["a","hreflang","DOMString",0,0],["a","type","DOMString",0,0],["a","href","USVString",0,0],["a","target","DOMString",0,0]],"html.idl"],["HTMLDataElement","HTMLElement",[["a","value","DOMString",0,0]],"html.idl"],["HTMLTimeElement","HTMLElement",[["a","dateTime","DOMString",0,0]],"html.idl"],["HTMLSpanElement","HTMLElement",[],"html.idl"],["HTMLBRElement","HTMLElement",[["a","clear","DOMString",0,0]],"html.idl"],["HTMLModElement","HTMLElement",[["a","cite","USVString",0,0],["a","dateTime","DOMString",0,0]],"html.idl"],["HTMLPictureElement","HTMLElement",[],"html.idl"],["HTMLSourceElement","HTMLElement",[["a","src","USVString",0,0],["a","type","DOMString",0,0],["a","srcset","USVString",0,0],["a","sizes","DOMString",0,0],["a","media","DOMString",0,0],["a","width","unsigned long",0,0],["a","height","unsigned long",0,0]],"html.idl"],["HTMLImageElement","HTMLElement",[["a","alt","DOMString",0,0],["a","src","USVString",0,0],["a","srcset","USVString",0,0],["a","sizes","DOMString",0,0],["a","crossOrigin","DOMString?",0,0],["a","useMap","DOMString",0,0],["a","isMap","boolean",0,0],["a","controls","boolean",0,0],["a","width","unsigned long",0,0],["a","height","unsigned long",0,0],["a","naturalWidth","unsigned long",1,0],["a","naturalHeight","unsigned long",1,0],["a","complete","boolean",1,0],["a","currentSrc","USVString",1,0],["a","referrerPolicy","DOMString",0,0],["a","decoding","DOMString",0,0],["a","loading","DOMString",0,0],["a","fetchPriority","DOMString",0,0],["o","decode","",0,0],["a","name","DOMString",0,0],["a","lowsrc","USVString",0,0],["a","align","DOMString",0,0],["a","hspace","unsigned long",0,0],["a","vspace","unsigned long",0,0],["a","longDesc","USVString",0,0],["a","border","DOMString",0,0]],"html.idl"],["HTMLIFrameElement","HTMLElement",[["a","src","USVString",0,0],["a","srcdoc","TrustedHTML or DOMString",0,0],["a","name","DOMString",0,0],["a","sandbox","DOMTokenList",1,0],["a","allow","DOMString",0,0],["a","allowFullscreen","boolean",0,0],["a","width","DOMString",0,0],["a","height","DOMString",0,0],["a","referrerPolicy","DOMString",0,0],["a","loading","DOMString",0,0],["a","contentDocument","Document?",1,0],["a","contentWindow","WindowProxy?",1,0],["o","getSVGDocument","",0,0],["a","align","DOMString",0,0],["a","scrolling","DOMString",0,0],["a","frameBorder","DOMString",0,0],["a","longDesc","USVString",0,0],["a","marginHeight","DOMString",0,0],["a","marginWidth","DOMString",0,0]],"html.idl"],["HTMLEmbedElement","HTMLElement",[["a","src","USVString",0,0],["a","type","DOMString",0,0],["a","width","DOMString",0,0],["a","height","DOMString",0,0],["o","getSVGDocument","",0,0],["a","align","DOMString",0,0],["a","name","DOMString",0,0],["a","hspace","unsigned long",0,0],["a","vspace","unsigned long",0,0]],"html.idl"],["HTMLObjectElement","HTMLElement",[["a","data","USVString",0,0],["a","type","DOMString",0,0],["a","name","DOMString",0,0],["a","form","HTMLFormElement?",1,0],["a","width","DOMString",0,0],["a","height","DOMString",0,0],["a","contentDocument","Document?",1,0],["a","contentWindow","WindowProxy?",1,0],["o","getSVGDocument","",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["a","align","DOMString",0,0],["a","archive","DOMString",0,0],["a","code","DOMString",0,0],["a","declare","boolean",0,0],["a","hspace","unsigned long",0,0],["a","standby","DOMString",0,0],["a","vspace","unsigned long",0,0],["a","codeBase","DOMString",0,0],["a","codeType","DOMString",0,0],["a","useMap","DOMString",0,0],["a","border","DOMString",0,0]],"html.idl"],["HTMLVideoElement","HTMLMediaElement",[["a","width","unsigned long",0,0],["a","height","unsigned long",0,0],["a","videoWidth","unsigned long",1,0],["a","videoHeight","unsigned long",1,0],["a","poster","USVString",0,0],["a","playsInline","boolean",0,0]],"html.idl"],["HTMLAudioElement","HTMLMediaElement",[],"html.idl"],["HTMLTrackElement","HTMLElement",[["a","kind","DOMString",0,0],["a","src","USVString",0,0],["a","srclang","DOMString",0,0],["a","label","DOMString",0,0],["a","default","boolean",0,0],["c","NONE",0],["c","LOADING",1],["c","LOADED",2],["c","ERROR",3],["a","readyState","unsigned short",1,0],["a","track","TextTrack",1,0]],"html.idl"],["HTMLMediaElement","HTMLElement",[["a","error","MediaError?",1,0],["a","src","USVString",0,0],["a","srcObject","MediaProvider?",0,0],["a","currentSrc","USVString",1,0],["a","crossOrigin","DOMString?",0,0],["c","NETWORK_EMPTY",0],["c","NETWORK_IDLE",1],["c","NETWORK_LOADING",2],["c","NETWORK_NO_SOURCE",3],["a","networkState","unsigned short",1,0],["a","preload","DOMString",0,0],["a","buffered","TimeRanges",1,0],["o","load","",0,0],["o","canPlayType","",1,0],["c","HAVE_NOTHING",0],["c","HAVE_METADATA",1],["c","HAVE_CURRENT_DATA",2],["c","HAVE_FUTURE_DATA",3],["c","HAVE_ENOUGH_DATA",4],["a","readyState","unsigned short",1,0],["a","seeking","boolean",1,0],["a","currentTime","double",0,0],["o","fastSeek","",1,0],["a","duration","unrestricted double",1,0],["o","getStartDate","",0,0],["a","paused","boolean",1,0],["a","defaultPlaybackRate","double",0,0],["a","playbackRate","double",0,0],["a","preservesPitch","boolean",0,0],["a","played","TimeRanges",1,0],["a","seekable","TimeRanges",1,0],["a","ended","boolean",1,0],["a","autoplay","boolean",0,0],["a","loop","boolean",0,0],["o","play","",0,0],["o","pause","",0,0],["a","controls","boolean",0,0],["a","volume","double",0,0],["a","muted","boolean",0,0],["a","defaultMuted","boolean",0,0],["a","loading","DOMString",0,0],["a","audioTracks","AudioTrackList",1,0],["a","videoTracks","VideoTrackList",1,0],["a","textTracks","TextTrackList",1,0],["o","addTextTrack","",1,0]],"html.idl"],["MediaError",null,[["c","MEDIA_ERR_ABORTED",1],["c","MEDIA_ERR_NETWORK",2],["c","MEDIA_ERR_DECODE",3],["c","MEDIA_ERR_SRC_NOT_SUPPORTED",4],["a","code","unsigned short",1,0],["a","message","DOMString",1,0]],"html.idl"],["AudioTrackList","EventTarget",[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","getTrackById","",1,0],["a","onchange","EventHandler",0,0],["a","onaddtrack","EventHandler",0,0],["a","onremovetrack","EventHandler",0,0]],"html.idl"],["AudioTrack",null,[["a","id","DOMString",1,0],["a","kind","DOMString",1,0],["a","label","DOMString",1,0],["a","language","DOMString",1,0],["a","enabled","boolean",0,0]],"html.idl"],["VideoTrackList","EventTarget",[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","getTrackById","",1,0],["a","selectedIndex","long",1,0],["a","onchange","EventHandler",0,0],["a","onaddtrack","EventHandler",0,0],["a","onremovetrack","EventHandler",0,0]],"html.idl"],["VideoTrack",null,[["a","id","DOMString",1,0],["a","kind","DOMString",1,0],["a","label","DOMString",1,0],["a","language","DOMString",1,0],["a","selected","boolean",0,0]],"html.idl"],["TextTrackList","EventTarget",[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","getTrackById","",1,0],["a","onchange","EventHandler",0,0],["a","onaddtrack","EventHandler",0,0],["a","onremovetrack","EventHandler",0,0]],"html.idl"],["TextTrack","EventTarget",[["a","kind","TextTrackKind",1,0],["a","label","DOMString",1,0],["a","language","DOMString",1,0],["a","id","DOMString",1,0],["a","inBandMetadataTrackDispatchType","DOMString",1,0],["a","mode","TextTrackMode",0,0],["a","cues","TextTrackCueList?",1,0],["a","activeCues","TextTrackCueList?",1,0],["o","addCue","",1,0],["o","removeCue","",1,0],["a","oncuechange","EventHandler",0,0]],"html.idl"],["TextTrackCueList",null,[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","getCueById","",1,0]],"html.idl"],["TextTrackCue","EventTarget",[["a","track","TextTrack?",1,0],["a","id","DOMString",0,0],["a","startTime","double",0,0],["a","endTime","unrestricted double",0,0],["a","pauseOnExit","boolean",0,0],["a","onenter","EventHandler",0,0],["a","onexit","EventHandler",0,0]],"html.idl"],["TimeRanges",null,[["a","length","unsigned long",1,0],["o","start","",1,0],["o","end","",1,0]],"html.idl"],["TrackEvent","Event",[["a","track","VideoTrack or AudioTrack or TextTrack",1,0]],"html.idl"],["HTMLMapElement","HTMLElement",[["a","name","DOMString",0,0],["a","areas","HTMLCollection",1,0]],"html.idl"],["HTMLAreaElement","HTMLElement",[["a","alt","DOMString",0,0],["a","coords","DOMString",0,0],["a","shape","DOMString",0,0],["a","download","DOMString",0,0],["a","ping","USVString",0,0],["a","rel","DOMString",0,0],["a","relList","DOMTokenList",1,0],["a","referrerPolicy","DOMString",0,0],["a","noHref","boolean",0,0],["a","origin","USVString",1,0],["a","protocol","USVString",0,0],["a","username","USVString",0,0],["a","password","USVString",0,0],["a","host","USVString",0,0],["a","hostname","USVString",0,0],["a","port","USVString",0,0],["a","pathname","USVString",0,0],["a","search","USVString",0,0],["a","hash","USVString",0,0],["a","hreflang","DOMString",0,0],["a","type","DOMString",0,0],["a","href","USVString",0,0],["a","target","DOMString",0,0]],"html.idl"],["HTMLTableElement","HTMLElement",[["a","caption","HTMLTableCaptionElement?",0,0],["o","createCaption","",0,0],["o","deleteCaption","",0,0],["a","tHead","HTMLTableSectionElement?",0,0],["o","createTHead","",0,0],["o","deleteTHead","",0,0],["a","tFoot","HTMLTableSectionElement?",0,0],["o","createTFoot","",0,0],["o","deleteTFoot","",0,0],["a","tBodies","HTMLCollection",1,0],["o","createTBody","",0,0],["a","rows","HTMLCollection",1,0],["o","insertRow","",0,0],["o","deleteRow","",1,0],["a","align","DOMString",0,0],["a","border","DOMString",0,0],["a","frame","DOMString",0,0],["a","rules","DOMString",0,0],["a","summary","DOMString",0,0],["a","width","DOMString",0,0],["a","bgColor","DOMString",0,0],["a","cellPadding","DOMString",0,0],["a","cellSpacing","DOMString",0,0]],"html.idl"],["HTMLTableCaptionElement","HTMLElement",[["a","align","DOMString",0,0]],"html.idl"],["HTMLTableColElement","HTMLElement",[["a","span","unsigned long",0,0],["a","align","DOMString",0,0],["a","ch","DOMString",0,0],["a","chOff","DOMString",0,0],["a","vAlign","DOMString",0,0],["a","width","DOMString",0,0]],"html.idl"],["HTMLTableSectionElement","HTMLElement",[["a","rows","HTMLCollection",1,0],["o","insertRow","",0,0],["o","deleteRow","",1,0],["a","align","DOMString",0,0],["a","ch","DOMString",0,0],["a","chOff","DOMString",0,0],["a","vAlign","DOMString",0,0]],"html.idl"],["HTMLTableRowElement","HTMLElement",[["a","rowIndex","long",1,0],["a","sectionRowIndex","long",1,0],["a","cells","HTMLCollection",1,0],["o","insertCell","",0,0],["o","deleteCell","",1,0],["a","align","DOMString",0,0],["a","ch","DOMString",0,0],["a","chOff","DOMString",0,0],["a","vAlign","DOMString",0,0],["a","bgColor","DOMString",0,0]],"html.idl"],["HTMLTableCellElement","HTMLElement",[["a","colSpan","unsigned long",0,0],["a","rowSpan","unsigned long",0,0],["a","headers","DOMString",0,0],["a","cellIndex","long",1,0],["a","scope","DOMString",0,0],["a","abbr","DOMString",0,0],["a","align","DOMString",0,0],["a","axis","DOMString",0,0],["a","height","DOMString",0,0],["a","width","DOMString",0,0],["a","ch","DOMString",0,0],["a","chOff","DOMString",0,0],["a","noWrap","boolean",0,0],["a","vAlign","DOMString",0,0],["a","bgColor","DOMString",0,0]],"html.idl"],["HTMLFormElement","HTMLElement",[["a","acceptCharset","DOMString",0,0],["a","action","USVString",0,0],["a","autocomplete","DOMString",0,0],["a","enctype","DOMString",0,0],["a","encoding","DOMString",0,0],["a","method","DOMString",0,0],["a","name","DOMString",0,0],["a","noValidate","boolean",0,0],["a","target","DOMString",0,0],["a","rel","DOMString",0,0],["a","relList","DOMTokenList",1,0],["a","elements","HTMLFormControlsCollection",1,0],["a","length","unsigned long",1,0],["o","","getter",1,0],["o","","getter",1,0],["o","submit","",0,0],["o","requestSubmit","",0,0],["o","reset","",0,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0]],"html.idl"],["HTMLLabelElement","HTMLElement",[["a","form","HTMLFormElement?",1,0],["a","htmlFor","DOMString",0,0],["a","control","HTMLElement?",1,0]],"html.idl"],["HTMLInputElement","HTMLElement",[["a","accept","DOMString",0,0],["a","alpha","boolean",0,0],["a","alt","DOMString",0,0],["a","autocomplete","DOMString",0,0],["a","defaultChecked","boolean",0,0],["a","checked","boolean",0,0],["a","colorSpace","DOMString",0,0],["a","dirName","DOMString",0,0],["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","files","FileList?",0,0],["a","formAction","USVString",0,0],["a","formEnctype","DOMString",0,0],["a","formMethod","DOMString",0,0],["a","formNoValidate","boolean",0,0],["a","formTarget","DOMString",0,0],["a","height","unsigned long",0,0],["a","indeterminate","boolean",0,0],["a","list","HTMLDataListElement?",1,0],["a","max","DOMString",0,0],["a","maxLength","long",0,0],["a","min","DOMString",0,0],["a","minLength","long",0,0],["a","multiple","boolean",0,0],["a","name","DOMString",0,0],["a","pattern","DOMString",0,0],["a","placeholder","DOMString",0,0],["a","readOnly","boolean",0,0],["a","required","boolean",0,0],["a","size","unsigned long",0,0],["a","src","USVString",0,0],["a","step","DOMString",0,0],["a","switch","boolean",0,0],["a","type","DOMString",0,0],["a","defaultValue","DOMString",0,0],["a","value","DOMString",0,0],["a","valueAsDate","object?",0,0],["a","valueAsNumber","unrestricted double",0,0],["a","width","unsigned long",0,0],["o","stepUp","",0,0],["o","stepDown","",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["a","labels","NodeList?",1,0],["o","select","",0,0],["a","selectionStart","unsigned long?",0,0],["a","selectionEnd","unsigned long?",0,0],["a","selectionDirection","DOMString?",0,0],["o","setRangeText","",1,0],["o","setRangeText","",3,0],["o","setSelectionRange","",2,0],["o","showPicker","",0,0],["a","align","DOMString",0,0],["a","useMap","DOMString",0,0],["a","hspace","unsigned long",0,0],["a","vspace","unsigned long",0,0],["a","popoverTargetElement","Element?",0,0],["a","popoverTargetAction","DOMString",0,0]],"html.idl"],["HTMLButtonElement","HTMLElement",[["a","command","DOMString",0,0],["a","commandForElement","Element?",0,0],["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","formAction","USVString",0,0],["a","formEnctype","DOMString",0,0],["a","formMethod","DOMString",0,0],["a","formNoValidate","boolean",0,0],["a","formTarget","DOMString",0,0],["a","name","DOMString",0,0],["a","type","DOMString",0,0],["a","value","DOMString",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["a","labels","NodeList",1,0],["a","popoverTargetElement","Element?",0,0],["a","popoverTargetAction","DOMString",0,0]],"html.idl"],["HTMLSelectElement","HTMLElement",[["a","autocomplete","DOMString",0,0],["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","multiple","boolean",0,0],["a","name","DOMString",0,0],["a","required","boolean",0,0],["a","size","unsigned long",0,0],["a","type","DOMString",1,0],["a","options","HTMLOptionsCollection",1,0],["a","length","unsigned long",0,0],["o","item","getter",1,0],["o","namedItem","",1,0],["o","add","",1,0],["o","remove","",0,0],["o","remove","",1,0],["o","","setter",2,0],["a","selectedOptions","HTMLCollection",1,0],["a","selectedIndex","long",0,0],["a","value","DOMString",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["o","showPicker","",0,0],["a","labels","NodeList",1,0]],"html.idl"],["HTMLDataListElement","HTMLElement",[["a","options","HTMLCollection",1,0]],"html.idl"],["HTMLOptGroupElement","HTMLElement",[["a","disabled","boolean",0,0],["a","label","DOMString",0,0]],"html.idl"],["HTMLOptionElement","HTMLElement",[["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","label","DOMString",0,0],["a","defaultSelected","boolean",0,0],["a","selected","boolean",0,0],["a","value","DOMString",0,0],["a","text","DOMString",0,0],["a","index","long",1,0]],"html.idl"],["HTMLTextAreaElement","HTMLElement",[["a","autocomplete","DOMString",0,0],["a","cols","unsigned long",0,0],["a","dirName","DOMString",0,0],["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","maxLength","long",0,0],["a","minLength","long",0,0],["a","name","DOMString",0,0],["a","placeholder","DOMString",0,0],["a","readOnly","boolean",0,0],["a","required","boolean",0,0],["a","rows","unsigned long",0,0],["a","wrap","DOMString",0,0],["a","type","DOMString",1,0],["a","defaultValue","DOMString",0,0],["a","value","DOMString",0,0],["a","textLength","unsigned long",1,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["a","labels","NodeList",1,0],["o","select","",0,0],["a","selectionStart","unsigned long",0,0],["a","selectionEnd","unsigned long",0,0],["a","selectionDirection","DOMString",0,0],["o","setRangeText","",1,0],["o","setRangeText","",3,0],["o","setSelectionRange","",2,0]],"html.idl"],["HTMLOutputElement","HTMLElement",[["a","htmlFor","DOMTokenList",1,0],["a","form","HTMLFormElement?",1,0],["a","name","DOMString",0,0],["a","type","DOMString",1,0],["a","defaultValue","DOMString",0,0],["a","value","DOMString",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0],["a","labels","NodeList",1,0]],"html.idl"],["HTMLProgressElement","HTMLElement",[["a","value","double",0,0],["a","max","double",0,0],["a","position","double",1,0],["a","labels","NodeList",1,0]],"html.idl"],["HTMLMeterElement","HTMLElement",[["a","value","double",0,0],["a","min","double",0,0],["a","max","double",0,0],["a","low","double",0,0],["a","high","double",0,0],["a","optimum","double",0,0],["a","labels","NodeList",1,0]],"html.idl"],["HTMLFieldSetElement","HTMLElement",[["a","disabled","boolean",0,0],["a","form","HTMLFormElement?",1,0],["a","name","DOMString",0,0],["a","type","DOMString",1,0],["a","elements","HTMLCollection",1,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["o","setCustomValidity","",1,0]],"html.idl"],["HTMLLegendElement","HTMLElement",[["a","form","HTMLFormElement?",1,0],["a","align","DOMString",0,0]],"html.idl"],["HTMLSelectedContentElement","HTMLElement",[],"html.idl"],["ValidityState",null,[["a","valueMissing","boolean",1,0],["a","typeMismatch","boolean",1,0],["a","patternMismatch","boolean",1,0],["a","tooLong","boolean",1,0],["a","tooShort","boolean",1,0],["a","rangeUnderflow","boolean",1,0],["a","rangeOverflow","boolean",1,0],["a","stepMismatch","boolean",1,0],["a","badInput","boolean",1,0],["a","customError","boolean",1,0],["a","valid","boolean",1,0]],"html.idl"],["SubmitEvent","Event",[["a","submitter","HTMLElement?",1,0]],"html.idl"],["FormDataEvent","Event",[["a","formData","FormData",1,0]],"html.idl"],["HTMLDetailsElement","HTMLElement",[["a","name","DOMString",0,0],["a","open","boolean",0,0]],"html.idl"],["HTMLDialogElement","HTMLElement",[["a","open","boolean",0,0],["a","returnValue","DOMString",0,0],["a","closedBy","DOMString",0,0],["o","show","",0,0],["o","showModal","",0,0],["o","close","",0,0],["o","requestClose","",0,0]],"html.idl"],["HTMLScriptElement","HTMLElement",[["a","type","DOMString",0,0],["a","src","TrustedScriptURL or USVString",0,0],["a","noModule","boolean",0,0],["a","async","boolean",0,0],["a","defer","boolean",0,0],["a","blocking","DOMTokenList",1,0],["a","crossOrigin","DOMString?",0,0],["a","referrerPolicy","DOMString",0,0],["a","integrity","DOMString",0,0],["a","fetchPriority","DOMString",0,0],["a","innerText","TrustedScript or DOMString",0,0],["a","textContent","TrustedScript or DOMString",0,0],["a","text","TrustedScript or DOMString",0,0],["o","supports","static",1,0],["a","charset","DOMString",0,0],["a","event","DOMString",0,0],["a","htmlFor","DOMString",0,0]],"html.idl"],["HTMLTemplateElement","HTMLElement",[["a","content","DocumentFragment",1,0],["a","htmlFor","DOMString",0,0],["a","shadowRootMode","DOMString",0,0],["a","shadowRootDelegatesFocus","boolean",0,0],["a","shadowRootSerializable","boolean",0,0],["a","shadowRootSlotAssignment","DOMString",0,0],["a","shadowRootClonable","boolean",0,0],["a","shadowRootCustomElementRegistry","DOMString",0,0]],"html.idl"],["HTMLSlotElement","HTMLElement",[["a","name","DOMString",0,0],["o","assignedNodes","",0,0],["o","assignedElements","",0,0],["o","assign","",0,0]],"html.idl"],["HTMLCanvasElement","HTMLElement",[["a","width","unsigned long",0,0],["a","height","unsigned long",0,0],["o","getContext","",1,0],["o","toDataURL","",0,0],["o","toBlob","",1,0],["o","transferControlToOffscreen","",0,0]],"html.idl"],["CanvasRenderingContext2D",null,[["a","canvas","HTMLCanvasElement",1,0],["o","getContextAttributes","",0,0],["o","save","",0,0],["o","restore","",0,0],["o","reset","",0,0],["o","isContextLost","",0,0],["o","scale","",2,0],["o","rotate","",1,0],["o","translate","",2,0],["o","transform","",6,0],["o","getTransform","",0,0],["o","setTransform","",6,0],["o","resetTransform","",0,0],["a","globalAlpha","unrestricted double",0,0],["a","globalCompositeOperation","DOMString",0,0],["a","imageSmoothingEnabled","boolean",0,0],["a","imageSmoothingQuality","ImageSmoothingQuality",0,0],["a","strokeStyle","DOMString or CanvasGradient or CanvasPattern",0,0],["a","fillStyle","DOMString or CanvasGradient or CanvasPattern",0,0],["o","createLinearGradient","",4,0],["o","createRadialGradient","",6,0],["o","createConicGradient","",3,0],["o","createPattern","",2,0],["a","shadowOffsetX","unrestricted double",0,0],["a","shadowOffsetY","unrestricted double",0,0],["a","shadowBlur","unrestricted double",0,0],["a","shadowColor","DOMString",0,0],["a","filter","DOMString",0,0],["o","clearRect","",4,0],["o","fillRect","",4,0],["o","strokeRect","",4,0],["o","beginPath","",0,0],["o","fill","",0,0],["o","stroke","",0,0],["o","clip","",0,0],["o","isPointInPath","",2,0],["o","isPointInStroke","",2,0],["o","drawFocusIfNeeded","",1,0],["o","fillText","",3,0],["o","strokeText","",3,0],["o","measureText","",1,0],["o","drawImage","",3,0],["o","createImageData","",2,0],["o","getImageData","",4,0],["o","putImageData","",3,0],["a","lineWidth","unrestricted double",0,0],["a","lineCap","CanvasLineCap",0,0],["a","lineJoin","CanvasLineJoin",0,0],["a","miterLimit","unrestricted double",0,0],["o","setLineDash","",1,0],["o","getLineDash","",0,0],["a","lineDashOffset","unrestricted double",0,0],["a","lang","DOMString",0,0],["a","font","DOMString",0,0],["a","textAlign","CanvasTextAlign",0,0],["a","textBaseline","CanvasTextBaseline",0,0],["a","direction","CanvasDirection",0,0],["a","letterSpacing","DOMString",0,0],["a","fontKerning","CanvasFontKerning",0,0],["a","fontStretch","CanvasFontStretch",0,0],["a","fontVariantCaps","CanvasFontVariantCaps",0,0],["a","textRendering","CanvasTextRendering",0,0],["a","wordSpacing","DOMString",0,0],["o","closePath","",0,0],["o","moveTo","",2,0],["o","lineTo","",2,0],["o","quadraticCurveTo","",4,0],["o","bezierCurveTo","",6,0],["o","arcTo","",5,0],["o","rect","",4,0],["o","roundRect","",4,0],["o","arc","",5,0],["o","ellipse","",7,0]],"html.idl"],["CanvasGradient",null,[["o","addColorStop","",2,0]],"html.idl"],["CanvasPattern",null,[["o","setTransform","",0,0]],"html.idl"],["TextMetrics",null,[["a","width","double",1,0],["a","actualBoundingBoxLeft","double",1,0],["a","actualBoundingBoxRight","double",1,0],["a","fontBoundingBoxAscent","double",1,0],["a","fontBoundingBoxDescent","double",1,0],["a","actualBoundingBoxAscent","double",1,0],["a","actualBoundingBoxDescent","double",1,0],["a","emHeightAscent","double",1,0],["a","emHeightDescent","double",1,0],["a","hangingBaseline","double",1,0],["a","alphabeticBaseline","double",1,0],["a","ideographicBaseline","double",1,0]],"html.idl"],["Path2D",null,[["o","addPath","",1,0],["o","closePath","",0,0],["o","moveTo","",2,0],["o","lineTo","",2,0],["o","quadraticCurveTo","",4,0],["o","bezierCurveTo","",6,0],["o","arcTo","",5,0],["o","rect","",4,0],["o","roundRect","",4,0],["o","arc","",5,0],["o","ellipse","",7,0]],"html.idl"],["ImageBitmapRenderingContext",null,[["a","canvas","HTMLCanvasElement or OffscreenCanvas",1,0],["o","transferFromImageBitmap","",1,0]],"html.idl"],["OffscreenCanvas","EventTarget",[["a","width","unsigned long long",0,0],["a","height","unsigned long long",0,0],["o","getContext","",1,0],["o","transferToImageBitmap","",0,0],["o","convertToBlob","",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0]],"html.idl"],["OffscreenCanvasRenderingContext2D",null,[["a","canvas","OffscreenCanvas",1,0],["o","getContextAttributes","",0,0],["o","save","",0,0],["o","restore","",0,0],["o","reset","",0,0],["o","isContextLost","",0,0],["o","scale","",2,0],["o","rotate","",1,0],["o","translate","",2,0],["o","transform","",6,0],["o","getTransform","",0,0],["o","setTransform","",6,0],["o","resetTransform","",0,0],["a","globalAlpha","unrestricted double",0,0],["a","globalCompositeOperation","DOMString",0,0],["a","imageSmoothingEnabled","boolean",0,0],["a","imageSmoothingQuality","ImageSmoothingQuality",0,0],["a","strokeStyle","DOMString or CanvasGradient or CanvasPattern",0,0],["a","fillStyle","DOMString or CanvasGradient or CanvasPattern",0,0],["o","createLinearGradient","",4,0],["o","createRadialGradient","",6,0],["o","createConicGradient","",3,0],["o","createPattern","",2,0],["a","shadowOffsetX","unrestricted double",0,0],["a","shadowOffsetY","unrestricted double",0,0],["a","shadowBlur","unrestricted double",0,0],["a","shadowColor","DOMString",0,0],["a","filter","DOMString",0,0],["o","clearRect","",4,0],["o","fillRect","",4,0],["o","strokeRect","",4,0],["o","beginPath","",0,0],["o","fill","",0,0],["o","stroke","",0,0],["o","clip","",0,0],["o","isPointInPath","",2,0],["o","isPointInStroke","",2,0],["o","fillText","",3,0],["o","strokeText","",3,0],["o","measureText","",1,0],["o","drawImage","",3,0],["o","createImageData","",2,0],["o","getImageData","",4,0],["o","putImageData","",3,0],["a","lineWidth","unrestricted double",0,0],["a","lineCap","CanvasLineCap",0,0],["a","lineJoin","CanvasLineJoin",0,0],["a","miterLimit","unrestricted double",0,0],["o","setLineDash","",1,0],["o","getLineDash","",0,0],["a","lineDashOffset","unrestricted double",0,0],["a","lang","DOMString",0,0],["a","font","DOMString",0,0],["a","textAlign","CanvasTextAlign",0,0],["a","textBaseline","CanvasTextBaseline",0,0],["a","direction","CanvasDirection",0,0],["a","letterSpacing","DOMString",0,0],["a","fontKerning","CanvasFontKerning",0,0],["a","fontStretch","CanvasFontStretch",0,0],["a","fontVariantCaps","CanvasFontVariantCaps",0,0],["a","textRendering","CanvasTextRendering",0,0],["a","wordSpacing","DOMString",0,0],["o","closePath","",0,0],["o","moveTo","",2,0],["o","lineTo","",2,0],["o","quadraticCurveTo","",4,0],["o","bezierCurveTo","",6,0],["o","arcTo","",5,0],["o","rect","",4,0],["o","roundRect","",4,0],["o","arc","",5,0],["o","ellipse","",7,0]],"html.idl"],["CustomElementRegistry",null,[["o","define","",2,0],["o","get","",1,0],["o","getName","",1,0],["o","whenDefined","",1,0],["o","upgrade","",1,0],["o","initialize","",1,0]],"html.idl"],["ElementInternals",null,[["a","shadowRoot","ShadowRoot?",1,0],["o","setFormValue","",1,0],["a","form","HTMLFormElement?",1,0],["o","setValidity","",0,0],["a","willValidate","boolean",1,0],["a","validity","ValidityState",1,0],["a","validationMessage","DOMString",1,0],["o","checkValidity","",0,0],["o","reportValidity","",0,0],["a","labels","NodeList",1,0],["a","states","CustomStateSet",1,0]],"html.idl"],["CustomStateSet",null,[],"html.idl"],["VisibilityStateEntry","PerformanceEntry",[["a","name","DOMString",1,0],["a","entryType","DOMString",1,0],["a","startTime","DOMHighResTimeStamp",1,0],["a","duration","unsigned long",1,0]],"html.idl"],["UserActivation",null,[["a","hasBeenActive","boolean",1,0],["a","isActive","boolean",1,0]],"html.idl"],["Navigator",null,[["a","userActivation","UserActivation",1,0],["a","appCodeName","DOMString",1,0],["a","appName","DOMString",1,0],["a","appVersion","DOMString",1,0],["a","platform","DOMString",1,0],["a","product","DOMString",1,0],["a","productSub","DOMString",1,0],["a","userAgent","DOMString",1,0],["a","vendor","DOMString",1,0],["a","vendorSub","DOMString",1,0],["o","taintEnabled","",0,0],["a","oscpu","DOMString",1,0],["a","language","DOMString",1,0],["a","languages","FrozenArray<DOMString>",1,0],["a","onLine","boolean",1,0],["o","registerProtocolHandler","",2,0],["o","unregisterProtocolHandler","",2,0],["a","cookieEnabled","boolean",1,0],["a","plugins","PluginArray",1,0],["a","mimeTypes","MimeTypeArray",1,0],["o","javaEnabled","",0,0],["a","pdfViewerEnabled","boolean",1,0],["a","hardwareConcurrency","unsigned long long",1,0]],"html.idl"],["ToggleEvent","Event",[["a","oldState","DOMString",1,0],["a","newState","DOMString",1,0],["a","source","Element?",1,0]],"html.idl"],["CommandEvent","Event",[["a","source","Element?",1,0],["a","command","DOMString",1,0]],"html.idl"],["CloseWatcher","EventTarget",[["o","requestClose","",0,0],["o","close","",0,0],["o","destroy","",0,0],["a","oncancel","EventHandler",0,0],["a","onclose","EventHandler",0,0]],"html.idl"],["DataTransfer",null,[["a","dropEffect","DOMString",0,0],["a","effectAllowed","DOMString",0,0],["a","items","DataTransferItemList",1,0],["o","setDragImage","",3,0],["a","types","FrozenArray<DOMString>",1,0],["o","getData","",1,0],["o","setData","",2,0],["o","clearData","",0,0],["a","files","FileList",1,0]],"html.idl"],["DataTransferItemList",null,[["a","length","unsigned long",1,0],["o","","getter",1,0],["o","add","",2,0],["o","add","",1,0],["o","remove","",1,0],["o","clear","",0,0]],"html.idl"],["DataTransferItem",null,[["a","kind","DOMString",1,0],["a","type","DOMString",1,0],["o","getAsString","",1,0],["o","getAsFile","",0,0]],"html.idl"],["DragEvent","MouseEvent",[["a","dataTransfer","DataTransfer?",1,0]],"html.idl"],["Origin",null,[["o","from","static",1,0],["a","opaque","boolean",1,0],["o","isSameOrigin","",1,0],["o","isSameSite","",1,0]],"html.idl"],["Window","EventTarget",[["a","window","WindowProxy",1,0],["a","self","WindowProxy",1,0],["a","document","Document",1,0],["a","name","DOMString",0,0],["a","location","Location",1,0],["a","history","History",1,0],["a","navigation","Navigation",1,0],["a","customElements","CustomElementRegistry",1,0],["a","locationbar","BarProp",1,0],["a","menubar","BarProp",1,0],["a","personalbar","BarProp",1,0],["a","scrollbars","BarProp",1,0],["a","statusbar","BarProp",1,0],["a","toolbar","BarProp",1,0],["a","status","DOMString",0,0],["o","close","",0,0],["a","closed","boolean",1,0],["o","stop","",0,0],["o","focus","",0,0],["o","blur","",0,0],["a","frames","WindowProxy",1,0],["a","length","unsigned long",1,0],["a","top","WindowProxy?",1,0],["a","opener","any",0,0],["a","parent","WindowProxy?",1,0],["a","frameElement","Element?",1,0],["o","open","",0,0],["o","","getter",1,0],["a","navigator","Navigator",1,0],["a","clientInformation","Navigator",1,0],["a","originAgentCluster","boolean",1,0],["o","alert","",0,0],["o","alert","",1,0],["o","confirm","",0,0],["o","prompt","",0,0],["o","print","",0,0],["o","postMessage","",2,0],["o","postMessage","",1,0],["o","captureEvents","",0,0],["o","releaseEvents","",0,0],["a","external","External",1,0],["a","event","Event or undefined",1,0],["a","onabort","EventHandler",0,0],["a","onauxclick","EventHandler",0,0],["a","onbeforeinput","EventHandler",0,0],["a","onbeforematch","EventHandler",0,0],["a","onbeforetoggle","EventHandler",0,0],["a","onblur","EventHandler",0,0],["a","oncancel","EventHandler",0,0],["a","oncanplay","EventHandler",0,0],["a","oncanplaythrough","EventHandler",0,0],["a","onchange","EventHandler",0,0],["a","onclick","EventHandler",0,0],["a","onclose","EventHandler",0,0],["a","oncommand","EventHandler",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextmenu","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0],["a","oncopy","EventHandler",0,0],["a","oncuechange","EventHandler",0,0],["a","oncut","EventHandler",0,0],["a","ondblclick","EventHandler",0,0],["a","ondrag","EventHandler",0,0],["a","ondragend","EventHandler",0,0],["a","ondragenter","EventHandler",0,0],["a","ondragleave","EventHandler",0,0],["a","ondragover","EventHandler",0,0],["a","ondragstart","EventHandler",0,0],["a","ondrop","EventHandler",0,0],["a","ondurationchange","EventHandler",0,0],["a","onemptied","EventHandler",0,0],["a","onended","EventHandler",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onfocus","EventHandler",0,0],["a","onformdata","EventHandler",0,0],["a","oninput","EventHandler",0,0],["a","oninvalid","EventHandler",0,0],["a","onkeydown","EventHandler",0,0],["a","onkeypress","EventHandler",0,0],["a","onkeyup","EventHandler",0,0],["a","onload","EventHandler",0,0],["a","onloadeddata","EventHandler",0,0],["a","onloadedmetadata","EventHandler",0,0],["a","onloadstart","EventHandler",0,0],["a","onmousedown","EventHandler",0,0],["a","onmouseenter","EventHandler",0,0],["a","onmouseleave","EventHandler",0,0],["a","onmousemove","EventHandler",0,0],["a","onmouseout","EventHandler",0,0],["a","onmouseover","EventHandler",0,0],["a","onmouseup","EventHandler",0,0],["a","onpaste","EventHandler",0,0],["a","onpause","EventHandler",0,0],["a","onplay","EventHandler",0,0],["a","onplaying","EventHandler",0,0],["a","onprogress","EventHandler",0,0],["a","onratechange","EventHandler",0,0],["a","onreset","EventHandler",0,0],["a","onresize","EventHandler",0,0],["a","onscroll","EventHandler",0,0],["a","onscrollend","EventHandler",0,0],["a","onsecuritypolicyviolation","EventHandler",0,0],["a","onseeked","EventHandler",0,0],["a","onseeking","EventHandler",0,0],["a","onselect","EventHandler",0,0],["a","onslotchange","EventHandler",0,0],["a","onstalled","EventHandler",0,0],["a","onsubmit","EventHandler",0,0],["a","onsuspend","EventHandler",0,0],["a","ontimeupdate","EventHandler",0,0],["a","ontoggle","EventHandler",0,0],["a","onvolumechange","EventHandler",0,0],["a","onwaiting","EventHandler",0,0],["a","onwebkitanimationend","EventHandler",0,0],["a","onwebkitanimationiteration","EventHandler",0,0],["a","onwebkitanimationstart","EventHandler",0,0],["a","onwebkittransitionend","EventHandler",0,0],["a","onwheel","EventHandler",0,0],["a","onafterprint","EventHandler",0,0],["a","onbeforeprint","EventHandler",0,0],["a","onbeforeunload","OnBeforeUnloadEventHandler",0,0],["a","onhashchange","EventHandler",0,0],["a","onlanguagechange","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0],["a","onoffline","EventHandler",0,0],["a","ononline","EventHandler",0,0],["a","onpagehide","EventHandler",0,0],["a","onpagereveal","EventHandler",0,0],["a","onpageshow","EventHandler",0,0],["a","onpageswap","EventHandler",0,0],["a","onpopstate","EventHandler",0,0],["a","onrejectionhandled","EventHandler",0,0],["a","onstorage","EventHandler",0,0],["a","onunhandledrejection","EventHandler",0,0],["a","onunload","EventHandler",0,0],["a","origin","USVString",1,0],["a","isSecureContext","boolean",1,0],["a","crossOriginIsolated","boolean",1,0],["o","reportError","",1,0],["o","btoa","",1,0],["o","atob","",1,0],["o","setTimeout","",1,0],["o","clearTimeout","",0,0],["o","setInterval","",1,0],["o","clearInterval","",0,0],["o","queueMicrotask","",1,0],["o","createImageBitmap","",1,0],["o","structuredClone","",1,0],["o","requestAnimationFrame","",1,0],["o","cancelAnimationFrame","",1,0],["a","sessionStorage","Storage",1,0],["a","localStorage","Storage",1,0]],"html.idl"],["BarProp",null,[["a","visible","boolean",1,0]],"html.idl"],["Location",null,[["a","href","USVString",0,0],["a","origin","USVString",1,0],["a","protocol","USVString",0,0],["a","host","USVString",0,0],["a","hostname","USVString",0,0],["a","port","USVString",0,0],["a","pathname","USVString",0,0],["a","search","USVString",0,0],["a","hash","USVString",0,0],["o","assign","",1,0],["o","replace","",1,0],["o","reload","",0,0],["a","ancestorOrigins","DOMStringList",1,0]],"html.idl"],["History",null,[["a","length","unsigned long",1,0],["a","scrollRestoration","ScrollRestoration",0,0],["a","state","any",1,0],["o","go","",0,0],["o","back","",0,0],["o","forward","",0,0],["o","pushState","",2,0],["o","replaceState","",2,0]],"html.idl"],["Navigation","EventTarget",[["o","entries","",0,0],["a","currentEntry","NavigationHistoryEntry?",1,0],["o","updateCurrentEntry","",1,0],["a","transition","NavigationTransition?",1,0],["a","activation","NavigationActivation?",1,0],["a","canGoBack","boolean",1,0],["a","canGoForward","boolean",1,0],["o","navigate","",1,0],["o","reload","",0,0],["o","traverseTo","",1,0],["o","back","",0,0],["o","forward","",0,0],["a","onnavigate","EventHandler",0,0],["a","onnavigatesuccess","EventHandler",0,0],["a","onnavigateerror","EventHandler",0,0],["a","oncurrententrychange","EventHandler",0,0]],"html.idl"],["NavigationHistoryEntry","EventTarget",[["a","url","USVString?",1,0],["a","key","DOMString",1,0],["a","id","DOMString",1,0],["a","index","long long",1,0],["a","sameDocument","boolean",1,0],["o","getState","",0,0],["a","ondispose","EventHandler",0,0]],"html.idl"],["NavigationTransition",null,[["a","navigationType","NavigationType",1,0],["a","from","NavigationHistoryEntry",1,0],["a","to","NavigationDestination",1,0],["a","committed","Promise<undefined>",1,0],["a","finished","Promise<undefined>",1,0]],"html.idl"],["NavigationActivation",null,[["a","from","NavigationHistoryEntry?",1,0],["a","entry","NavigationHistoryEntry",1,0],["a","navigationType","NavigationType",1,0]],"html.idl"],["NavigateEvent","Event",[["a","navigationType","NavigationType",1,0],["a","destination","NavigationDestination",1,0],["a","canIntercept","boolean",1,0],["a","userInitiated","boolean",1,0],["a","hashChange","boolean",1,0],["a","signal","AbortSignal",1,0],["a","formData","FormData?",1,0],["a","downloadRequest","DOMString?",1,0],["a","info","any",1,0],["a","hasUAVisualTransition","boolean",1,0],["a","sourceElement","Element?",1,0],["o","intercept","",0,0],["o","scroll","",0,0]],"html.idl"],["NavigationPrecommitController",null,[["o","redirect","",1,0],["o","addHandler","",1,0]],"html.idl"],["NavigationDestination",null,[["a","url","USVString",1,0],["a","key","DOMString",1,0],["a","id","DOMString",1,0],["a","index","long long",1,0],["a","sameDocument","boolean",1,0],["o","getState","",0,0]],"html.idl"],["NavigationCurrentEntryChangeEvent","Event",[["a","navigationType","NavigationType?",1,0],["a","from","NavigationHistoryEntry",1,0]],"html.idl"],["PopStateEvent","Event",[["a","state","any",1,0],["a","hasUAVisualTransition","boolean",1,0]],"html.idl"],["HashChangeEvent","Event",[["a","oldURL","USVString",1,0],["a","newURL","USVString",1,0]],"html.idl"],["PageSwapEvent","Event",[["a","activation","NavigationActivation?",1,0],["a","viewTransition","ViewTransition?",1,0]],"html.idl"],["PageRevealEvent","Event",[["a","viewTransition","ViewTransition?",1,0]],"html.idl"],["PageTransitionEvent","Event",[["a","persisted","boolean",1,0]],"html.idl"],["BeforeUnloadEvent","Event",[["a","returnValue","DOMString",0,0]],"html.idl"],["NotRestoredReasonDetails",null,[["a","reason","DOMString",1,0],["o","toJSON","",0,0]],"html.idl"],["NotRestoredReasons",null,[["a","src","USVString?",1,0],["a","id","DOMString?",1,0],["a","name","DOMString?",1,0],["a","url","USVString?",1,0],["a","reasons","FrozenArray<NotRestoredReasonDetails>",1,0],["a","children","FrozenArray<NotRestoredReasons>",1,0],["o","toJSON","",0,0]],"html.idl"],["ErrorEvent","Event",[["a","message","DOMString",1,0],["a","filename","USVString",1,0],["a","lineno","unsigned long",1,0],["a","colno","unsigned long",1,0],["a","error","any",1,0]],"html.idl"],["PromiseRejectionEvent","Event",[["a","promise","object",1,0],["a","reason","any",1,0]],"html.idl"],["Element","Node",[["o","setHTML","",1,0],["o","appendHTML","",1,0],["o","prependHTML","",1,0],["o","streamHTML","",0,0],["o","streamAppendHTML","",0,0],["o","streamPrependHTML","",0,0],["o","setHTMLUnsafe","",1,0],["o","appendHTMLUnsafe","",1,0],["o","prependHTMLUnsafe","",1,0],["o","streamHTMLUnsafe","",0,0],["o","streamAppendHTMLUnsafe","",0,0],["o","streamPrependHTMLUnsafe","",0,0],["o","getHTML","",0,0],["a","innerHTML","TrustedHTML or DOMString",0,0],["a","outerHTML","TrustedHTML or DOMString",0,0],["o","insertAdjacentHTML","",2,0],["a","namespaceURI","DOMString?",1,0],["a","prefix","DOMString?",1,0],["a","localName","DOMString",1,0],["a","tagName","DOMString",1,0],["a","id","DOMString",0,0],["a","className","DOMString",0,0],["a","classList","DOMTokenList",1,0],["a","slot","DOMString",0,0],["o","hasAttributes","",0,0],["a","attributes","NamedNodeMap",1,0],["o","getAttributeNames","",0,0],["o","getAttribute","",1,0],["o","getAttributeNS","",2,0],["o","setAttribute","",2,0],["o","setAttributeNS","",3,0],["o","removeAttribute","",1,0],["o","removeAttributeNS","",2,0],["o","toggleAttribute","",1,0],["o","hasAttribute","",1,0],["o","hasAttributeNS","",2,0],["o","getAttributeNode","",1,0],["o","getAttributeNodeNS","",2,0],["o","setAttributeNode","",1,0],["o","setAttributeNodeNS","",1,0],["o","removeAttributeNode","",1,0],["o","attachShadow","",1,0],["a","shadowRoot","ShadowRoot?",1,0],["a","customElementRegistry","CustomElementRegistry?",1,0],["o","closest","",1,0],["o","matches","",1,0],["o","webkitMatchesSelector","",1,0],["o","getElementsByTagName","",1,0],["o","getElementsByTagNameNS","",2,0],["o","getElementsByClassName","",1,0],["o","insertAdjacentElement","",2,0],["o","insertAdjacentText","",2,0],["a","children","HTMLCollection",1,0],["a","firstElementChild","Element?",1,0],["a","lastElementChild","Element?",1,0],["a","childElementCount","unsigned long",1,0],["o","prepend","",0,0],["o","append","",0,0],["o","replaceChildren","",0,0],["o","moveBefore","",2,0],["o","querySelector","",1,0],["o","querySelectorAll","",1,0],["o","beforeHTML","",1,0],["o","afterHTML","",1,0],["o","replaceWithHTML","",1,0],["o","streamBeforeHTML","",0,0],["o","streamAfterHTML","",0,0],["o","streamReplaceWithHTML","",0,0],["o","beforeHTMLUnsafe","",1,0],["o","afterHTMLUnsafe","",1,0],["o","replaceWithHTMLUnsafe","",1,0],["o","streamBeforeHTMLUnsafe","",0,0],["o","streamAfterHTMLUnsafe","",0,0],["o","streamReplaceWithHTMLUnsafe","",0,0],["a","previousElementSibling","Element?",1,0],["a","nextElementSibling","Element?",1,0],["o","before","",0,0],["o","after","",0,0],["o","replaceWith","",0,0],["o","remove","",0,0],["a","assignedSlot","HTMLSlotElement?",1,0]],"html.idl"],["ShadowRoot","DocumentFragment",[["o","setHTML","",1,0],["o","appendHTML","",1,0],["o","prependHTML","",1,0],["o","streamHTML","",0,0],["o","streamAppendHTML","",0,0],["o","streamPrependHTML","",0,0],["o","setHTMLUnsafe","",1,0],["o","appendHTMLUnsafe","",1,0],["o","prependHTMLUnsafe","",1,0],["o","streamHTMLUnsafe","",0,0],["o","streamAppendHTMLUnsafe","",0,0],["o","streamPrependHTMLUnsafe","",0,0],["o","getHTML","",0,0],["a","innerHTML","TrustedHTML or DOMString",0,0],["a","mode","ShadowRootMode",1,0],["a","delegatesFocus","boolean",1,0],["a","serializable","boolean",1,0],["a","slotAssignment","SlotAssignmentMode",1,0],["a","clonable","boolean",1,0],["a","host","Element",1,0],["a","onslotchange","EventHandler",0,0],["a","activeElement","Element?",1,0],["a","customElementRegistry","CustomElementRegistry?",1,0]],"html.idl"],["DOMParser",null,[["o","parseFromString","",2,0]],"html.idl"],["Range","NodeRange",[["o","createContextualFragment","",1,0],["a","commonAncestorContainer","Node",1,0],["o","setStart","",2,0],["o","setEnd","",2,0],["o","setStartBefore","",1,0],["o","setStartAfter","",1,0],["o","setEndBefore","",1,0],["o","setEndAfter","",1,0],["o","collapse","",0,0],["o","selectNode","",1,0],["o","selectNodeContents","",1,0],["c","START_TO_START",0],["c","START_TO_END",1],["c","END_TO_END",2],["c","END_TO_START",3],["o","compareBoundaryPoints","",2,0],["o","deleteContents","",0,0],["o","extractContents","",0,0],["o","cloneContents","",0,0],["o","insertNode","",1,0],["o","surroundContents","",1,0],["o","cloneRange","",0,0],["o","detach","",0,0],["o","isPointInRange","",2,0],["o","comparePoint","",2,0],["o","intersectsNode","",1,0],["o","","stringifier",0,0]],"html.idl"],["XMLSerializer",null,[["o","serializeToString","",1,0]],"html.idl"],["Sanitizer",null,[["o","get","",0,0],["o","allowElement","",1,0],["o","removeElement","",1,0],["o","replaceElementWithChildren","",1,0],["o","allowProcessingInstruction","",1,0],["o","removeProcessingInstruction","",1,0],["o","allowAttribute","",1,0],["o","removeAttribute","",1,0],["o","setComments","",1,0],["o","setDataAttributes","",1,0],["o","setJavascriptURLs","",1,0],["o","removeUnsafe","",0,0]],"html.idl"],["PluginArray",null,[["o","refresh","",0,0],["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","namedItem","getter",1,0]],"html.idl"],["MimeTypeArray",null,[["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","namedItem","getter",1,0]],"html.idl"],["Plugin",null,[["a","name","DOMString",1,0],["a","description","DOMString",1,0],["a","filename","DOMString",1,0],["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","namedItem","getter",1,0]],"html.idl"],["MimeType",null,[["a","type","DOMString",1,0],["a","description","DOMString",1,0],["a","suffixes","DOMString",1,0],["a","enabledPlugin","Plugin",1,0]],"html.idl"],["ImageData",null,[["a","width","unsigned long",1,0],["a","height","unsigned long",1,0],["a","data","ImageDataArray",1,0],["a","pixelFormat","ImageDataPixelFormat",1,0],["a","colorSpace","PredefinedColorSpace",1,0]],"html.idl"],["ImageBitmap",null,[["a","width","unsigned long",1,0],["a","height","unsigned long",1,0],["o","close","",0,0]],"html.idl"],["MessageEvent","Event",[["a","data","any",1,0],["a","origin","USVString",1,0],["a","lastEventId","DOMString",1,0],["a","source","MessageEventSource?",1,0],["a","ports","FrozenArray<MessagePort>",1,0],["o","initMessageEvent","",1,0]],"html.idl"],["EventSource","EventTarget",[["a","url","USVString",1,0],["a","withCredentials","boolean",1,0],["c","CONNECTING",0],["c","OPEN",1],["c","CLOSED",2],["a","readyState","unsigned short",1,0],["a","onopen","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onerror","EventHandler",0,0],["o","close","",0,0]],"html.idl"],["MessageChannel",null,[["a","port1","MessagePort",1,0],["a","port2","MessagePort",1,0]],"html.idl"],["MessagePort","EventTarget",[["o","postMessage","",2,0],["o","postMessage","",1,0],["o","start","",0,0],["o","close","",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0]],"html.idl"],["BroadcastChannel","EventTarget",[["a","name","DOMString",1,0],["o","postMessage","",1,0],["o","close","",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0]],"html.idl"],["WorkerGlobalScope","EventTarget",[["a","self","WorkerGlobalScope",1,0],["a","location","WorkerLocation",1,0],["a","navigator","WorkerNavigator",1,0],["o","importScripts","",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onlanguagechange","EventHandler",0,0],["a","onoffline","EventHandler",0,0],["a","ononline","EventHandler",0,0],["a","onrejectionhandled","EventHandler",0,0],["a","onunhandledrejection","EventHandler",0,0],["a","origin","USVString",1,0],["a","isSecureContext","boolean",1,0],["a","crossOriginIsolated","boolean",1,0],["o","reportError","",1,0],["o","btoa","",1,0],["o","atob","",1,0],["o","setTimeout","",1,0],["o","clearTimeout","",0,0],["o","setInterval","",1,0],["o","clearInterval","",0,0],["o","queueMicrotask","",1,0],["o","createImageBitmap","",1,0],["o","structuredClone","",1,0]],"html.idl"],["DedicatedWorkerGlobalScope","WorkerGlobalScope",[["a","name","DOMString",1,0],["o","postMessage","",2,0],["o","postMessage","",1,0],["o","close","",0,0],["o","requestAnimationFrame","",1,0],["o","cancelAnimationFrame","",1,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0]],"html.idl"],["SharedWorkerGlobalScope","WorkerGlobalScope",[["a","name","DOMString",1,0],["o","close","",0,0],["a","onconnect","EventHandler",0,0]],"html.idl"],["Worker","EventTarget",[["o","terminate","",0,0],["o","postMessage","",2,0],["o","postMessage","",1,0],["a","onerror","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0]],"html.idl"],["SharedWorker","EventTarget",[["a","port","MessagePort",1,0],["a","onerror","EventHandler",0,0]],"html.idl"],["WorkerNavigator",null,[["a","appCodeName","DOMString",1,0],["a","appName","DOMString",1,0],["a","appVersion","DOMString",1,0],["a","platform","DOMString",1,0],["a","product","DOMString",1,0],["a","productSub","DOMString",1,0],["a","userAgent","DOMString",1,0],["a","vendor","DOMString",1,0],["a","vendorSub","DOMString",1,0],["o","taintEnabled","",0,0],["a","oscpu","DOMString",1,0],["a","language","DOMString",1,0],["a","languages","FrozenArray<DOMString>",1,0],["a","onLine","boolean",1,0],["a","hardwareConcurrency","unsigned long long",1,0]],"html.idl"],["WorkerLocation",null,[["a","href","USVString",1,0],["a","origin","USVString",1,0],["a","protocol","USVString",1,0],["a","host","USVString",1,0],["a","hostname","USVString",1,0],["a","port","USVString",1,0],["a","pathname","USVString",1,0],["a","search","USVString",1,0],["a","hash","USVString",1,0]],"html.idl"],["WorkletGlobalScope",null,[],"html.idl"],["Worklet",null,[["o","addModule","",1,0]],"html.idl"],["Storage",null,[["a","length","unsigned long",1,0],["o","key","",1,0],["o","getItem","getter",1,0],["o","setItem","setter",2,0],["o","removeItem","deleter",1,0],["o","clear","",0,0]],"html.idl"],["StorageEvent","Event",[["a","key","DOMString?",1,0],["a","oldValue","DOMString?",1,0],["a","newValue","DOMString?",1,0],["a","url","USVString",1,0],["a","storageArea","Storage?",1,0],["o","initStorageEvent","",1,0]],"html.idl"],["HTMLMarqueeElement","HTMLElement",[["a","behavior","DOMString",0,0],["a","bgColor","DOMString",0,0],["a","direction","DOMString",0,0],["a","height","DOMString",0,0],["a","hspace","unsigned long",0,0],["a","loop","long",0,0],["a","scrollAmount","unsigned long",0,0],["a","scrollDelay","unsigned long",0,0],["a","trueSpeed","boolean",0,0],["a","vspace","unsigned long",0,0],["a","width","DOMString",0,0],["o","start","",0,0],["o","stop","",0,0]],"html.idl"],["HTMLFrameSetElement","HTMLElement",[["a","cols","DOMString",0,0],["a","rows","DOMString",0,0],["a","onafterprint","EventHandler",0,0],["a","onbeforeprint","EventHandler",0,0],["a","onbeforeunload","OnBeforeUnloadEventHandler",0,0],["a","onhashchange","EventHandler",0,0],["a","onlanguagechange","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0],["a","onoffline","EventHandler",0,0],["a","ononline","EventHandler",0,0],["a","onpagehide","EventHandler",0,0],["a","onpagereveal","EventHandler",0,0],["a","onpageshow","EventHandler",0,0],["a","onpageswap","EventHandler",0,0],["a","onpopstate","EventHandler",0,0],["a","onrejectionhandled","EventHandler",0,0],["a","onstorage","EventHandler",0,0],["a","onunhandledrejection","EventHandler",0,0],["a","onunload","EventHandler",0,0]],"html.idl"],["HTMLFrameElement","HTMLElement",[["a","name","DOMString",0,0],["a","scrolling","DOMString",0,0],["a","src","USVString",0,0],["a","frameBorder","DOMString",0,0],["a","longDesc","USVString",0,0],["a","noResize","boolean",0,0],["a","contentDocument","Document?",1,0],["a","contentWindow","WindowProxy?",1,0],["a","marginHeight","DOMString",0,0],["a","marginWidth","DOMString",0,0]],"html.idl"],["HTMLDirectoryElement","HTMLElement",[["a","compact","boolean",0,0]],"html.idl"],["HTMLFontElement","HTMLElement",[["a","color","DOMString",0,0],["a","face","DOMString",0,0],["a","size","DOMString",0,0]],"html.idl"],["HTMLParamElement","HTMLElement",[["a","name","DOMString",0,0],["a","value","DOMString",0,0],["a","type","DOMString",0,0],["a","valueType","DOMString",0,0]],"html.idl"],["External",null,[["o","AddSearchProvider","",0,0],["o","IsSearchProviderInstalled","",0,0]],"html.idl"],["Event",null,[["a","type","DOMString",1,0],["a","target","EventTarget?",1,0],["a","srcElement","EventTarget?",1,0],["a","currentTarget","EventTarget?",1,0],["o","composedPath","",0,0],["c","NONE",0],["c","CAPTURING_PHASE",1],["c","AT_TARGET",2],["c","BUBBLING_PHASE",3],["a","eventPhase","unsigned short",1,0],["o","stopPropagation","",0,0],["a","cancelBubble","boolean",0,0],["o","stopImmediatePropagation","",0,0],["a","bubbles","boolean",1,0],["a","cancelable","boolean",1,0],["a","returnValue","boolean",0,0],["o","preventDefault","",0,0],["a","defaultPrevented","boolean",1,0],["a","composed","boolean",1,0],["a","isTrusted","boolean",1,0],["a","timeStamp","DOMHighResTimeStamp",1,0],["o","initEvent","",1,0]],"dom.idl"],["CustomEvent","Event",[["a","detail","any",1,0],["o","initCustomEvent","",1,0]],"dom.idl"],["EventTarget",null,[["o","addEventListener","",2,0],["o","removeEventListener","",2,0],["o","dispatchEvent","",1,0]],"dom.idl"],["AbortController",null,[["a","signal","AbortSignal",1,0],["o","abort","",0,0]],"dom.idl"],["AbortSignal","EventTarget",[["o","abort","static",0,0],["o","timeout","static",1,0],["o","any","static",1,0],["a","aborted","boolean",1,0],["a","reason","any",1,0],["o","throwIfAborted","",0,0],["a","onabort","EventHandler",0,0]],"dom.idl"],["NodeList",null,[["o","item","getter",1,0],["a","length","unsigned long",1,0],["o","entries","",0,0]],"dom.idl"],["HTMLCollection",null,[["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","namedItem","getter",1,0]],"dom.idl"],["MutationObserver",null,[["o","observe","",1,0],["o","disconnect","",0,0],["o","takeRecords","",0,0]],"dom.idl"],["MutationRecord",null,[["a","type","DOMString",1,0],["a","target","Node",1,0],["a","addedNodes","NodeList",1,0],["a","removedNodes","NodeList",1,0],["a","previousSibling","Node?",1,0],["a","nextSibling","Node?",1,0],["a","attributeName","DOMString?",1,0],["a","attributeNamespace","DOMString?",1,0],["a","oldValue","DOMString?",1,0]],"dom.idl"],["Node","EventTarget",[["c","ELEMENT_NODE",1],["c","ATTRIBUTE_NODE",2],["c","TEXT_NODE",3],["c","CDATA_SECTION_NODE",4],["c","ENTITY_REFERENCE_NODE",5],["c","ENTITY_NODE",6],["c","PROCESSING_INSTRUCTION_NODE",7],["c","COMMENT_NODE",8],["c","DOCUMENT_NODE",9],["c","DOCUMENT_TYPE_NODE",10],["c","DOCUMENT_FRAGMENT_NODE",11],["c","NOTATION_NODE",12],["a","nodeType","unsigned short",1,0],["a","nodeName","DOMString",1,0],["a","baseURI","USVString",1,0],["a","isConnected","boolean",1,0],["a","ownerDocument","Document?",1,0],["o","getRootNode","",0,0],["a","parentNode","Node?",1,0],["a","parentElement","Element?",1,0],["o","hasChildNodes","",0,0],["a","childNodes","NodeList",1,0],["a","firstChild","Node?",1,0],["a","lastChild","Node?",1,0],["a","previousSibling","Node?",1,0],["a","nextSibling","Node?",1,0],["a","nodeValue","DOMString?",0,0],["a","textContent","DOMString?",0,0],["o","normalize","",0,0],["o","cloneNode","",0,0],["o","isEqualNode","",1,0],["o","isSameNode","",1,0],["c","DOCUMENT_POSITION_DISCONNECTED",1],["c","DOCUMENT_POSITION_PRECEDING",2],["c","DOCUMENT_POSITION_FOLLOWING",4],["c","DOCUMENT_POSITION_CONTAINS",8],["c","DOCUMENT_POSITION_CONTAINED_BY",16],["c","DOCUMENT_POSITION_IMPLEMENTATION_SPECIFIC",32],["o","compareDocumentPosition","",1,0],["o","contains","",1,0],["o","lookupPrefix","",1,0],["o","lookupNamespaceURI","",1,0],["o","isDefaultNamespace","",1,0],["o","insertBefore","",2,0],["o","appendChild","",1,0],["o","replaceChild","",2,0],["o","removeChild","",1,0]],"dom.idl"],["XMLDocument","Document",[],"dom.idl"],["DOMImplementation",null,[["o","createDocumentType","",3,0],["o","createDocument","",2,0],["o","createHTMLDocument","",0,0],["o","hasFeature","",0,0]],"dom.idl"],["DocumentType","Node",[["a","name","DOMString",1,0],["a","publicId","DOMString",1,0],["a","systemId","DOMString",1,0],["o","before","",0,0],["o","after","",0,0],["o","replaceWith","",0,0],["o","remove","",0,0]],"dom.idl"],["DocumentFragment","Node",[["o","getElementById","",1,0],["a","children","HTMLCollection",1,0],["a","firstElementChild","Element?",1,0],["a","lastElementChild","Element?",1,0],["a","childElementCount","unsigned long",1,0],["o","prepend","",0,0],["o","append","",0,0],["o","replaceChildren","",0,0],["o","moveBefore","",2,0],["o","querySelector","",1,0],["o","querySelectorAll","",1,0]],"dom.idl"],["NamedNodeMap",null,[["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","getNamedItem","getter",1,0],["o","getNamedItemNS","",2,0],["o","setNamedItem","",1,0],["o","setNamedItemNS","",1,0],["o","removeNamedItem","",1,0],["o","removeNamedItemNS","",2,0]],"dom.idl"],["Attr","Node",[["a","namespaceURI","DOMString?",1,0],["a","prefix","DOMString?",1,0],["a","localName","DOMString",1,0],["a","name","DOMString",1,0],["a","value","DOMString",0,0],["a","ownerElement","Element?",1,0],["a","specified","boolean",1,0]],"dom.idl"],["CharacterData","Node",[["a","data","DOMString",0,0],["a","length","unsigned long",1,0],["o","substringData","",2,0],["o","appendData","",1,0],["o","insertData","",2,0],["o","deleteData","",2,0],["o","replaceData","",3,0],["o","beforeHTML","",1,0],["o","afterHTML","",1,0],["o","replaceWithHTML","",1,0],["o","streamBeforeHTML","",0,0],["o","streamAfterHTML","",0,0],["o","streamReplaceWithHTML","",0,0],["o","beforeHTMLUnsafe","",1,0],["o","afterHTMLUnsafe","",1,0],["o","replaceWithHTMLUnsafe","",1,0],["o","streamBeforeHTMLUnsafe","",0,0],["o","streamAfterHTMLUnsafe","",0,0],["o","streamReplaceWithHTMLUnsafe","",0,0],["a","previousElementSibling","Element?",1,0],["a","nextElementSibling","Element?",1,0],["o","before","",0,0],["o","after","",0,0],["o","replaceWith","",0,0],["o","remove","",0,0]],"dom.idl"],["Text","CharacterData",[["o","splitText","",1,0],["a","wholeText","DOMString",1,0],["a","assignedSlot","HTMLSlotElement?",1,0]],"dom.idl"],["CDATASection","Text",[],"dom.idl"],["ProcessingInstruction","CharacterData",[["a","target","DOMString",1,0],["o","hasAttributes","",0,0],["o","getAttributeNames","",0,0],["o","getAttribute","",1,0],["o","setAttribute","",2,0],["o","removeAttribute","",1,0],["o","toggleAttribute","",1,0],["o","hasAttribute","",1,0]],"dom.idl"],["Comment","CharacterData",[],"dom.idl"],["AbstractRange",null,[["a","startOffset","unsigned long",1,0],["a","endOffset","unsigned long",1,0],["a","collapsed","boolean",1,0]],"dom.idl"],["NodeRange","AbstractRange",[["a","startContainer","Node",1,0],["a","endContainer","Node",1,0]],"dom.idl"],["StaticRange","NodeRange",[],"dom.idl"],["NodeIterator",null,[["a","root","Node",1,0],["a","referenceNode","Node",1,0],["a","pointerBeforeReferenceNode","boolean",1,0],["a","whatToShow","unsigned long",1,0],["a","filter","NodeFilter?",1,0],["o","nextNode","",0,0],["o","previousNode","",0,0],["o","detach","",0,0]],"dom.idl"],["TreeWalker",null,[["a","root","Node",1,0],["a","whatToShow","unsigned long",1,0],["a","filter","NodeFilter?",1,0],["a","currentNode","Node",0,0],["o","parentNode","",0,0],["o","firstChild","",0,0],["o","lastChild","",0,0],["o","previousSibling","",0,0],["o","nextSibling","",0,0],["o","previousNode","",0,0],["o","nextNode","",0,0]],"dom.idl"],["DOMTokenList",null,[["a","length","unsigned long",1,0],["o","item","getter",1,0],["o","contains","",1,0],["o","add","",0,0],["o","remove","",0,0],["o","toggle","",1,0],["o","replace","",2,0],["o","supports","",1,0],["a","value","DOMString",0,0],["o","entries","",0,0]],"dom.idl"],["XPathResult",null,[["c","ANY_TYPE",0],["c","NUMBER_TYPE",1],["c","STRING_TYPE",2],["c","BOOLEAN_TYPE",3],["c","UNORDERED_NODE_ITERATOR_TYPE",4],["c","ORDERED_NODE_ITERATOR_TYPE",5],["c","UNORDERED_NODE_SNAPSHOT_TYPE",6],["c","ORDERED_NODE_SNAPSHOT_TYPE",7],["c","ANY_UNORDERED_NODE_TYPE",8],["c","FIRST_ORDERED_NODE_TYPE",9],["a","resultType","unsigned short",1,0],["a","numberValue","unrestricted double",1,0],["a","stringValue","DOMString",1,0],["a","booleanValue","boolean",1,0],["a","singleNodeValue","Node?",1,0],["a","invalidIteratorState","boolean",1,0],["a","snapshotLength","unsigned long",1,0],["o","iterateNext","",0,0],["o","snapshotItem","",1,0]],"dom.idl"],["XPathExpression",null,[["o","evaluate","",1,0]],"dom.idl"],["XPathEvaluator",null,[["o","createExpression","",1,0],["o","createNSResolver","",1,0],["o","evaluate","",2,0]],"dom.idl"],["XSLTProcessor",null,[["o","importStylesheet","",1,0],["o","transformToFragment","",2,0],["o","transformToDocument","",1,0],["o","setParameter","",3,0],["o","getParameter","",2,0],["o","removeParameter","",2,0],["o","clearParameters","",0,0],["o","reset","",0,0]],"dom.idl"],["MathMLElement","Element",[["a","onabort","EventHandler",0,0],["a","onauxclick","EventHandler",0,0],["a","onbeforeinput","EventHandler",0,0],["a","onbeforematch","EventHandler",0,0],["a","onbeforetoggle","EventHandler",0,0],["a","onblur","EventHandler",0,0],["a","oncancel","EventHandler",0,0],["a","oncanplay","EventHandler",0,0],["a","oncanplaythrough","EventHandler",0,0],["a","onchange","EventHandler",0,0],["a","onclick","EventHandler",0,0],["a","onclose","EventHandler",0,0],["a","oncommand","EventHandler",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextmenu","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0],["a","oncopy","EventHandler",0,0],["a","oncuechange","EventHandler",0,0],["a","oncut","EventHandler",0,0],["a","ondblclick","EventHandler",0,0],["a","ondrag","EventHandler",0,0],["a","ondragend","EventHandler",0,0],["a","ondragenter","EventHandler",0,0],["a","ondragleave","EventHandler",0,0],["a","ondragover","EventHandler",0,0],["a","ondragstart","EventHandler",0,0],["a","ondrop","EventHandler",0,0],["a","ondurationchange","EventHandler",0,0],["a","onemptied","EventHandler",0,0],["a","onended","EventHandler",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onfocus","EventHandler",0,0],["a","onformdata","EventHandler",0,0],["a","oninput","EventHandler",0,0],["a","oninvalid","EventHandler",0,0],["a","onkeydown","EventHandler",0,0],["a","onkeypress","EventHandler",0,0],["a","onkeyup","EventHandler",0,0],["a","onload","EventHandler",0,0],["a","onloadeddata","EventHandler",0,0],["a","onloadedmetadata","EventHandler",0,0],["a","onloadstart","EventHandler",0,0],["a","onmousedown","EventHandler",0,0],["a","onmouseenter","EventHandler",0,0],["a","onmouseleave","EventHandler",0,0],["a","onmousemove","EventHandler",0,0],["a","onmouseout","EventHandler",0,0],["a","onmouseover","EventHandler",0,0],["a","onmouseup","EventHandler",0,0],["a","onpaste","EventHandler",0,0],["a","onpause","EventHandler",0,0],["a","onplay","EventHandler",0,0],["a","onplaying","EventHandler",0,0],["a","onprogress","EventHandler",0,0],["a","onratechange","EventHandler",0,0],["a","onreset","EventHandler",0,0],["a","onresize","EventHandler",0,0],["a","onscroll","EventHandler",0,0],["a","onscrollend","EventHandler",0,0],["a","onsecuritypolicyviolation","EventHandler",0,0],["a","onseeked","EventHandler",0,0],["a","onseeking","EventHandler",0,0],["a","onselect","EventHandler",0,0],["a","onslotchange","EventHandler",0,0],["a","onstalled","EventHandler",0,0],["a","onsubmit","EventHandler",0,0],["a","onsuspend","EventHandler",0,0],["a","ontimeupdate","EventHandler",0,0],["a","ontoggle","EventHandler",0,0],["a","onvolumechange","EventHandler",0,0],["a","onwaiting","EventHandler",0,0],["a","onwebkitanimationend","EventHandler",0,0],["a","onwebkitanimationiteration","EventHandler",0,0],["a","onwebkitanimationstart","EventHandler",0,0],["a","onwebkittransitionend","EventHandler",0,0],["a","onwheel","EventHandler",0,0],["a","dataset","DOMStringMap",1,0],["a","nonce","DOMString",0,0],["a","autofocus","boolean",0,0],["a","tabIndex","long",0,0],["o","focus","",0,0],["o","blur","",0,0]],"mathml-core.idl"],["MathMLAnchorElement","MathMLElement",[["a","href","USVString",0,0],["a","target","DOMString",0,0],["a","origin","USVString",1,0],["a","protocol","USVString",0,0],["a","username","USVString",0,0],["a","password","USVString",0,0],["a","host","USVString",0,0],["a","hostname","USVString",0,0],["a","port","USVString",0,0],["a","pathname","USVString",0,0],["a","search","USVString",0,0],["a","hash","USVString",0,0],["a","hreflang","DOMString",0,0],["a","type","DOMString",0,0]],"mathml-core.idl"],["SVGElement","Element",[["a","className","SVGAnimatedString",1,0],["a","ownerSVGElement","SVGSVGElement?",1,0],["a","viewportElement","SVGElement?",1,0],["a","onabort","EventHandler",0,0],["a","onauxclick","EventHandler",0,0],["a","onbeforeinput","EventHandler",0,0],["a","onbeforematch","EventHandler",0,0],["a","onbeforetoggle","EventHandler",0,0],["a","onblur","EventHandler",0,0],["a","oncancel","EventHandler",0,0],["a","oncanplay","EventHandler",0,0],["a","oncanplaythrough","EventHandler",0,0],["a","onchange","EventHandler",0,0],["a","onclick","EventHandler",0,0],["a","onclose","EventHandler",0,0],["a","oncommand","EventHandler",0,0],["a","oncontextlost","EventHandler",0,0],["a","oncontextmenu","EventHandler",0,0],["a","oncontextrestored","EventHandler",0,0],["a","oncopy","EventHandler",0,0],["a","oncuechange","EventHandler",0,0],["a","oncut","EventHandler",0,0],["a","ondblclick","EventHandler",0,0],["a","ondrag","EventHandler",0,0],["a","ondragend","EventHandler",0,0],["a","ondragenter","EventHandler",0,0],["a","ondragleave","EventHandler",0,0],["a","ondragover","EventHandler",0,0],["a","ondragstart","EventHandler",0,0],["a","ondrop","EventHandler",0,0],["a","ondurationchange","EventHandler",0,0],["a","onemptied","EventHandler",0,0],["a","onended","EventHandler",0,0],["a","onerror","OnErrorEventHandler",0,0],["a","onfocus","EventHandler",0,0],["a","onformdata","EventHandler",0,0],["a","oninput","EventHandler",0,0],["a","oninvalid","EventHandler",0,0],["a","onkeydown","EventHandler",0,0],["a","onkeypress","EventHandler",0,0],["a","onkeyup","EventHandler",0,0],["a","onload","EventHandler",0,0],["a","onloadeddata","EventHandler",0,0],["a","onloadedmetadata","EventHandler",0,0],["a","onloadstart","EventHandler",0,0],["a","onmousedown","EventHandler",0,0],["a","onmouseenter","EventHandler",0,0],["a","onmouseleave","EventHandler",0,0],["a","onmousemove","EventHandler",0,0],["a","onmouseout","EventHandler",0,0],["a","onmouseover","EventHandler",0,0],["a","onmouseup","EventHandler",0,0],["a","onpaste","EventHandler",0,0],["a","onpause","EventHandler",0,0],["a","onplay","EventHandler",0,0],["a","onplaying","EventHandler",0,0],["a","onprogress","EventHandler",0,0],["a","onratechange","EventHandler",0,0],["a","onreset","EventHandler",0,0],["a","onresize","EventHandler",0,0],["a","onscroll","EventHandler",0,0],["a","onscrollend","EventHandler",0,0],["a","onsecuritypolicyviolation","EventHandler",0,0],["a","onseeked","EventHandler",0,0],["a","onseeking","EventHandler",0,0],["a","onselect","EventHandler",0,0],["a","onslotchange","EventHandler",0,0],["a","onstalled","EventHandler",0,0],["a","onsubmit","EventHandler",0,0],["a","onsuspend","EventHandler",0,0],["a","ontimeupdate","EventHandler",0,0],["a","ontoggle","EventHandler",0,0],["a","onvolumechange","EventHandler",0,0],["a","onwaiting","EventHandler",0,0],["a","onwebkitanimationend","EventHandler",0,0],["a","onwebkitanimationiteration","EventHandler",0,0],["a","onwebkitanimationstart","EventHandler",0,0],["a","onwebkittransitionend","EventHandler",0,0],["a","onwheel","EventHandler",0,0],["a","dataset","DOMStringMap",1,0],["a","nonce","DOMString",0,0],["a","autofocus","boolean",0,0],["a","tabIndex","long",0,0],["o","focus","",0,0],["o","blur","",0,0]],"SVG.idl"],["SVGGraphicsElement","SVGElement",[["a","transform","SVGAnimatedTransformList",1,0],["o","getBBox","",0,0],["o","getCTM","",0,0],["o","getScreenCTM","",0,0],["a","requiredExtensions","SVGStringList",1,0],["a","systemLanguage","SVGStringList",1,0]],"SVG.idl"],["SVGGeometryElement","SVGGraphicsElement",[["a","pathLength","SVGAnimatedNumber",1,0],["o","isPointInFill","",0,0],["o","isPointInStroke","",0,0],["o","getTotalLength","",0,0],["o","getPointAtLength","",1,0]],"SVG.idl"],["SVGNumber",null,[["a","value","float",0,0]],"SVG.idl"],["SVGLength",null,[["c","SVG_LENGTHTYPE_UNKNOWN",0],["c","SVG_LENGTHTYPE_NUMBER",1],["c","SVG_LENGTHTYPE_PERCENTAGE",2],["c","SVG_LENGTHTYPE_EMS",3],["c","SVG_LENGTHTYPE_EXS",4],["c","SVG_LENGTHTYPE_PX",5],["c","SVG_LENGTHTYPE_CM",6],["c","SVG_LENGTHTYPE_MM",7],["c","SVG_LENGTHTYPE_IN",8],["c","SVG_LENGTHTYPE_PT",9],["c","SVG_LENGTHTYPE_PC",10],["a","unitType","unsigned short",1,0],["a","value","float",0,0],["a","valueInSpecifiedUnits","float",0,0],["a","valueAsString","DOMString",0,0],["o","newValueSpecifiedUnits","",2,0],["o","convertToSpecifiedUnits","",1,0]],"SVG.idl"],["SVGAngle",null,[["c","SVG_ANGLETYPE_UNKNOWN",0],["c","SVG_ANGLETYPE_UNSPECIFIED",1],["c","SVG_ANGLETYPE_DEG",2],["c","SVG_ANGLETYPE_RAD",3],["c","SVG_ANGLETYPE_GRAD",4],["a","unitType","unsigned short",1,0],["a","value","float",0,0],["a","valueInSpecifiedUnits","float",0,0],["a","valueAsString","DOMString",0,0],["o","newValueSpecifiedUnits","",2,0],["o","convertToSpecifiedUnits","",1,0]],"SVG.idl"],["SVGNumberList",null,[["a","length","unsigned long",1,0],["a","numberOfItems","unsigned long",1,0],["o","clear","",0,0],["o","initialize","",1,0],["o","getItem","getter",1,0],["o","insertItemBefore","",2,0],["o","replaceItem","",2,0],["o","removeItem","",1,0],["o","appendItem","",1,0],["o","","setter",2,0]],"SVG.idl"],["SVGLengthList",null,[["a","length","unsigned long",1,0],["a","numberOfItems","unsigned long",1,0],["o","clear","",0,0],["o","initialize","",1,0],["o","getItem","getter",1,0],["o","insertItemBefore","",2,0],["o","replaceItem","",2,0],["o","removeItem","",1,0],["o","appendItem","",1,0],["o","","setter",2,0]],"SVG.idl"],["SVGStringList",null,[["a","length","unsigned long",1,0],["a","numberOfItems","unsigned long",1,0],["o","clear","",0,0],["o","initialize","",1,0],["o","getItem","getter",1,0],["o","insertItemBefore","",2,0],["o","replaceItem","",2,0],["o","removeItem","",1,0],["o","appendItem","",1,0],["o","","setter",2,0]],"SVG.idl"],["SVGAnimatedBoolean",null,[["a","baseVal","boolean",0,0],["a","animVal","boolean",1,0]],"SVG.idl"],["SVGAnimatedEnumeration",null,[["a","baseVal","unsigned short",0,0],["a","animVal","unsigned short",1,0]],"SVG.idl"],["SVGAnimatedInteger",null,[["a","baseVal","long",0,0],["a","animVal","long",1,0]],"SVG.idl"],["SVGAnimatedNumber",null,[["a","baseVal","float",0,0],["a","animVal","float",1,0]],"SVG.idl"],["SVGAnimatedLength",null,[["a","baseVal","SVGLength",1,0],["a","animVal","SVGLength",1,0]],"SVG.idl"],["SVGAnimatedAngle",null,[["a","baseVal","SVGAngle",1,0],["a","animVal","SVGAngle",1,0]],"SVG.idl"],["SVGAnimatedString",null,[["a","baseVal","DOMString or TrustedScriptURL",0,0],["a","animVal","DOMString",1,0]],"SVG.idl"],["SVGAnimatedRect",null,[["a","baseVal","SVGRect",1,0],["a","animVal","SVGRect",1,0]],"SVG.idl"],["SVGAnimatedNumberList",null,[["a","baseVal","SVGNumberList",1,0],["a","animVal","SVGNumberList",1,0]],"SVG.idl"],["SVGAnimatedLengthList",null,[["a","baseVal","SVGLengthList",1,0],["a","animVal","SVGLengthList",1,0]],"SVG.idl"],["SVGUnitTypes",null,[["c","SVG_UNIT_TYPE_UNKNOWN",0],["c","SVG_UNIT_TYPE_USERSPACEONUSE",1],["c","SVG_UNIT_TYPE_OBJECTBOUNDINGBOX",2]],"SVG.idl"],["SVGSVGElement","SVGGraphicsElement",[["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0],["a","currentScale","float",0,0],["a","currentTranslate","SVGPoint",1,0],["o","getIntersectionList","",2,0],["o","getEnclosureList","",2,0],["o","checkIntersection","",2,0],["o","checkEnclosure","",2,0],["o","deselectAll","",0,0],["o","createSVGNumber","",0,0],["o","createSVGLength","",0,0],["o","createSVGAngle","",0,0],["o","createSVGPoint","",0,0],["o","createSVGMatrix","",0,0],["o","createSVGRect","",0,0],["o","createSVGTransform","",0,0],["o","createSVGTransformFromMatrix","",0,0],["o","getElementById","",1,0],["o","suspendRedraw","",1,0],["o","unsuspendRedraw","",1,0],["o","unsuspendRedrawAll","",0,0],["o","forceRedraw","",0,0],["a","viewBox","SVGAnimatedRect",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0],["a","onafterprint","EventHandler",0,0],["a","onbeforeprint","EventHandler",0,0],["a","onbeforeunload","OnBeforeUnloadEventHandler",0,0],["a","onhashchange","EventHandler",0,0],["a","onlanguagechange","EventHandler",0,0],["a","onmessage","EventHandler",0,0],["a","onmessageerror","EventHandler",0,0],["a","onoffline","EventHandler",0,0],["a","ononline","EventHandler",0,0],["a","onpagehide","EventHandler",0,0],["a","onpagereveal","EventHandler",0,0],["a","onpageshow","EventHandler",0,0],["a","onpageswap","EventHandler",0,0],["a","onpopstate","EventHandler",0,0],["a","onrejectionhandled","EventHandler",0,0],["a","onstorage","EventHandler",0,0],["a","onunhandledrejection","EventHandler",0,0],["a","onunload","EventHandler",0,0]],"SVG.idl"],["SVGGElement","SVGGraphicsElement",[],"SVG.idl"],["SVGDefsElement","SVGGraphicsElement",[],"SVG.idl"],["SVGDescElement","SVGElement",[],"SVG.idl"],["SVGMetadataElement","SVGElement",[],"SVG.idl"],["SVGTitleElement","SVGElement",[],"SVG.idl"],["SVGSymbolElement","SVGGraphicsElement",[["a","viewBox","SVGAnimatedRect",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0]],"SVG.idl"],["SVGUseElement","SVGGraphicsElement",[["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["ShadowAnimation","Animation",[["a","sourceAnimation","Animation",1,0]],"SVG.idl"],["SVGSwitchElement","SVGGraphicsElement",[],"SVG.idl"],["SVGStyleElement","SVGElement",[["a","type","DOMString",0,0],["a","media","DOMString",0,0],["a","title","DOMString",0,0],["a","disabled","boolean",0,0]],"SVG.idl"],["SVGTransform",null,[["c","SVG_TRANSFORM_UNKNOWN",0],["c","SVG_TRANSFORM_MATRIX",1],["c","SVG_TRANSFORM_TRANSLATE",2],["c","SVG_TRANSFORM_SCALE",3],["c","SVG_TRANSFORM_ROTATE",4],["c","SVG_TRANSFORM_SKEWX",5],["c","SVG_TRANSFORM_SKEWY",6],["a","type","unsigned short",1,0],["a","matrix","SVGMatrix",1,0],["a","angle","float",1,0],["o","setMatrix","",0,0],["o","setTranslate","",2,0],["o","setScale","",2,0],["o","setRotate","",3,0],["o","setSkewX","",1,0],["o","setSkewY","",1,0]],"SVG.idl"],["SVGTransformList",null,[["a","length","unsigned long",1,0],["a","numberOfItems","unsigned long",1,0],["o","clear","",0,0],["o","initialize","",1,0],["o","getItem","getter",1,0],["o","insertItemBefore","",2,0],["o","replaceItem","",2,0],["o","removeItem","",1,0],["o","appendItem","",1,0],["o","","setter",2,0],["o","createSVGTransformFromMatrix","",0,0],["o","consolidate","",0,0]],"SVG.idl"],["SVGAnimatedTransformList",null,[["a","baseVal","SVGTransformList",1,0],["a","animVal","SVGTransformList",1,0]],"SVG.idl"],["SVGPreserveAspectRatio",null,[["c","SVG_PRESERVEASPECTRATIO_UNKNOWN",0],["c","SVG_PRESERVEASPECTRATIO_NONE",1],["c","SVG_PRESERVEASPECTRATIO_XMINYMIN",2],["c","SVG_PRESERVEASPECTRATIO_XMIDYMIN",3],["c","SVG_PRESERVEASPECTRATIO_XMAXYMIN",4],["c","SVG_PRESERVEASPECTRATIO_XMINYMID",5],["c","SVG_PRESERVEASPECTRATIO_XMIDYMID",6],["c","SVG_PRESERVEASPECTRATIO_XMAXYMID",7],["c","SVG_PRESERVEASPECTRATIO_XMINYMAX",8],["c","SVG_PRESERVEASPECTRATIO_XMIDYMAX",9],["c","SVG_PRESERVEASPECTRATIO_XMAXYMAX",10],["c","SVG_MEETORSLICE_UNKNOWN",0],["c","SVG_MEETORSLICE_MEET",1],["c","SVG_MEETORSLICE_SLICE",2],["a","align","unsigned short",0,0],["a","meetOrSlice","unsigned short",0,0]],"SVG.idl"],["SVGAnimatedPreserveAspectRatio",null,[["a","baseVal","SVGPreserveAspectRatio",1,0],["a","animVal","SVGPreserveAspectRatio",1,0]],"SVG.idl"],["SVGRectElement","SVGGeometryElement",[["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0],["a","rx","SVGAnimatedLength",1,0],["a","ry","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGCircleElement","SVGGeometryElement",[["a","cx","SVGAnimatedLength",1,0],["a","cy","SVGAnimatedLength",1,0],["a","r","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGEllipseElement","SVGGeometryElement",[["a","cx","SVGAnimatedLength",1,0],["a","cy","SVGAnimatedLength",1,0],["a","rx","SVGAnimatedLength",1,0],["a","ry","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGLineElement","SVGGeometryElement",[["a","x1","SVGAnimatedLength",1,0],["a","y1","SVGAnimatedLength",1,0],["a","x2","SVGAnimatedLength",1,0],["a","y2","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGPointList",null,[["a","length","unsigned long",1,0],["a","numberOfItems","unsigned long",1,0],["o","clear","",0,0],["o","initialize","",1,0],["o","getItem","getter",1,0],["o","insertItemBefore","",2,0],["o","replaceItem","",2,0],["o","removeItem","",1,0],["o","appendItem","",1,0],["o","","setter",2,0]],"SVG.idl"],["SVGPolylineElement","SVGGeometryElement",[["a","points","SVGPointList",1,0],["a","animatedPoints","SVGPointList",1,0]],"SVG.idl"],["SVGPolygonElement","SVGGeometryElement",[["a","points","SVGPointList",1,0],["a","animatedPoints","SVGPointList",1,0]],"SVG.idl"],["SVGTextContentElement","SVGGraphicsElement",[["c","LENGTHADJUST_UNKNOWN",0],["c","LENGTHADJUST_SPACING",1],["c","LENGTHADJUST_SPACINGANDGLYPHS",2],["a","textLength","SVGAnimatedLength",1,0],["a","lengthAdjust","SVGAnimatedEnumeration",1,0],["o","getNumberOfChars","",0,0],["o","getComputedTextLength","",0,0],["o","getSubStringLength","",2,0],["o","getStartPositionOfChar","",1,0],["o","getEndPositionOfChar","",1,0],["o","getExtentOfChar","",1,0],["o","getRotationOfChar","",1,0],["o","getCharNumAtPosition","",0,0],["o","selectSubString","",2,0]],"SVG.idl"],["SVGTextPositioningElement","SVGTextContentElement",[["a","x","SVGAnimatedLengthList",1,0],["a","y","SVGAnimatedLengthList",1,0],["a","dx","SVGAnimatedLengthList",1,0],["a","dy","SVGAnimatedLengthList",1,0],["a","rotate","SVGAnimatedNumberList",1,0]],"SVG.idl"],["SVGTextElement","SVGTextPositioningElement",[],"SVG.idl"],["SVGTSpanElement","SVGTextPositioningElement",[],"SVG.idl"],["SVGTextPathElement","SVGTextContentElement",[["c","TEXTPATH_METHODTYPE_UNKNOWN",0],["c","TEXTPATH_METHODTYPE_ALIGN",1],["c","TEXTPATH_METHODTYPE_STRETCH",2],["c","TEXTPATH_SPACINGTYPE_UNKNOWN",0],["c","TEXTPATH_SPACINGTYPE_AUTO",1],["c","TEXTPATH_SPACINGTYPE_EXACT",2],["c","TEXTPATH_SIDETYPE_UNKNOWN",0],["c","TEXTPATH_SIDETYPE_LEFT",1],["c","TEXTPATH_SIDETYPE_RIGHT",2],["a","startOffset","SVGAnimatedLength",1,0],["a","method","SVGAnimatedEnumeration",1,0],["a","spacing","SVGAnimatedEnumeration",1,0],["a","side","SVGAnimatedEnumeration",1,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["SVGImageElement","SVGGraphicsElement",[["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0],["a","crossOrigin","DOMString?",0,0],["a","referrerPolicy","DOMString",0,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["SVGForeignObjectElement","SVGGraphicsElement",[["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGMarkerElement","SVGElement",[["c","SVG_MARKERUNITS_UNKNOWN",0],["c","SVG_MARKERUNITS_USERSPACEONUSE",1],["c","SVG_MARKERUNITS_STROKEWIDTH",2],["c","SVG_MARKER_ORIENT_UNKNOWN",0],["c","SVG_MARKER_ORIENT_AUTO",1],["c","SVG_MARKER_ORIENT_ANGLE",2],["c","SVG_MARKER_ORIENT_AUTO_START_REVERSE",3],["a","refX","SVGAnimatedLength",1,0],["a","refY","SVGAnimatedLength",1,0],["a","markerUnits","SVGAnimatedEnumeration",1,0],["a","markerWidth","SVGAnimatedLength",1,0],["a","markerHeight","SVGAnimatedLength",1,0],["a","orientType","SVGAnimatedEnumeration",1,0],["a","orientAngle","SVGAnimatedAngle",1,0],["a","orient","DOMString",0,0],["o","setOrientToAuto","",0,0],["o","setOrientToAngle","",1,0],["a","viewBox","SVGAnimatedRect",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0]],"SVG.idl"],["SVGGradientElement","SVGElement",[["c","SVG_SPREADMETHOD_UNKNOWN",0],["c","SVG_SPREADMETHOD_PAD",1],["c","SVG_SPREADMETHOD_REFLECT",2],["c","SVG_SPREADMETHOD_REPEAT",3],["a","gradientUnits","SVGAnimatedEnumeration",1,0],["a","gradientTransform","SVGAnimatedTransformList",1,0],["a","spreadMethod","SVGAnimatedEnumeration",1,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["SVGLinearGradientElement","SVGGradientElement",[["a","x1","SVGAnimatedLength",1,0],["a","y1","SVGAnimatedLength",1,0],["a","x2","SVGAnimatedLength",1,0],["a","y2","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGRadialGradientElement","SVGGradientElement",[["a","cx","SVGAnimatedLength",1,0],["a","cy","SVGAnimatedLength",1,0],["a","r","SVGAnimatedLength",1,0],["a","fx","SVGAnimatedLength",1,0],["a","fy","SVGAnimatedLength",1,0],["a","fr","SVGAnimatedLength",1,0]],"SVG.idl"],["SVGStopElement","SVGElement",[["a","offset","SVGAnimatedNumber",1,0]],"SVG.idl"],["SVGPatternElement","SVGElement",[["a","patternUnits","SVGAnimatedEnumeration",1,0],["a","patternContentUnits","SVGAnimatedEnumeration",1,0],["a","patternTransform","SVGAnimatedTransformList",1,0],["a","x","SVGAnimatedLength",1,0],["a","y","SVGAnimatedLength",1,0],["a","width","SVGAnimatedLength",1,0],["a","height","SVGAnimatedLength",1,0],["a","viewBox","SVGAnimatedRect",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["SVGScriptElement","SVGElement",[["a","type","DOMString",0,0],["a","crossOrigin","DOMString?",0,0],["a","referrerPolicy","DOMString",0,0],["a","href","SVGAnimatedString",1,0]],"SVG.idl"],["SVGAElement","SVGGraphicsElement",[["a","target","SVGAnimatedString",1,0],["a","download","DOMString",0,0],["a","ping","USVString",0,0],["a","rel","DOMString",0,0],["a","relList","DOMTokenList",1,0],["a","referrerPolicy","DOMString",0,0],["a","href","SVGAnimatedString",1,0],["a","origin","USVString",1,0],["a","protocol","USVString",0,0],["a","username","USVString",0,0],["a","password","USVString",0,0],["a","host","USVString",0,0],["a","hostname","USVString",0,0],["a","port","USVString",0,0],["a","pathname","USVString",0,0],["a","search","USVString",0,0],["a","hash","USVString",0,0],["a","hreflang","DOMString",0,0],["a","type","DOMString",0,0]],"SVG.idl"],["SVGViewElement","SVGElement",[["a","viewBox","SVGAnimatedRect",1,0],["a","preserveAspectRatio","SVGAnimatedPreserveAspectRatio",1,0]],"SVG.idl"]];
  var T = {"a":"HTMLAnchorElement","abbr":"HTMLElement","address":"HTMLElement","area":"HTMLAreaElement","article":"HTMLElement","aside":"HTMLElement","audio":"HTMLAudioElement","b":"HTMLElement","base":"HTMLBaseElement","bdi":"HTMLElement","bdo":"HTMLElement","blockquote":"HTMLQuoteElement","body":"HTMLBodyElement","br":"HTMLBRElement","button":"HTMLButtonElement","canvas":"HTMLCanvasElement","caption":"HTMLTableCaptionElement","cite":"HTMLElement","code":"HTMLElement","col":"HTMLTableColElement","colgroup":"HTMLTableColElement","data":"HTMLDataElement","datalist":"HTMLDataListElement","dd":"HTMLElement","del":"HTMLModElement","details":"HTMLDetailsElement","dfn":"HTMLElement","dialog":"HTMLDialogElement","div":"HTMLDivElement","dl":"HTMLDListElement","dt":"HTMLElement","em":"HTMLElement","embed":"HTMLEmbedElement","fieldset":"HTMLFieldSetElement","figcaption":"HTMLElement","figure":"HTMLElement","footer":"HTMLElement","form":"HTMLFormElement","h1":"HTMLHeadingElement","h2":"HTMLHeadingElement","h3":"HTMLHeadingElement","h4":"HTMLHeadingElement","h5":"HTMLHeadingElement","h6":"HTMLHeadingElement","head":"HTMLHeadElement","header":"HTMLElement","hgroup":"HTMLElement","hr":"HTMLHRElement","html":"HTMLHtmlElement","i":"HTMLElement","iframe":"HTMLIFrameElement","img":"HTMLImageElement","input":"HTMLInputElement","ins":"HTMLModElement","kbd":"HTMLElement","label":"HTMLLabelElement","legend":"HTMLLegendElement","li":"HTMLLIElement","link":"HTMLLinkElement","main":"HTMLElement","map":"HTMLMapElement","mark":"HTMLElement","menu":"HTMLMenuElement","meta":"HTMLMetaElement","meter":"HTMLMeterElement","nav":"HTMLElement","noscript":"HTMLElement","object":"HTMLObjectElement","ol":"HTMLOListElement","optgroup":"HTMLOptGroupElement","option":"HTMLOptionElement","output":"HTMLOutputElement","p":"HTMLParagraphElement","picture":"HTMLPictureElement","pre":"HTMLPreElement","progress":"HTMLProgressElement","q":"HTMLQuoteElement","rp":"HTMLElement","rt":"HTMLElement","ruby":"HTMLElement","s":"HTMLElement","samp":"HTMLElement","script":"HTMLScriptElement","search":"HTMLElement","section":"HTMLElement","select":"HTMLSelectElement","slot":"HTMLSlotElement","small":"HTMLElement","source":"HTMLSourceElement","span":"HTMLElement","strong":"HTMLElement","style":"HTMLStyleElement","sub":"HTMLElement","summary":"HTMLElement","sup":"HTMLElement","table":"HTMLTableElement","tbody":"HTMLTableSectionElement","td":"HTMLTableCellElement","template":"HTMLTemplateElement","textarea":"HTMLTextAreaElement","tfoot":"HTMLTableSectionElement","th":"HTMLTableCellElement","thead":"HTMLTableSectionElement","time":"HTMLTimeElement","title":"HTMLTitleElement","tr":"HTMLTableRowElement","track":"HTMLTrackElement","u":"HTMLElement","ul":"HTMLUListElement","var":"HTMLElement","video":"HTMLVideoElement","wbr":"HTMLElement"};
  var E = ["HTMLAnchorElement","HTMLElement","HTMLAreaElement","HTMLAudioElement","HTMLBaseElement","HTMLQuoteElement","HTMLBodyElement","HTMLBRElement","HTMLButtonElement","HTMLCanvasElement","HTMLTableCaptionElement","HTMLTableColElement","HTMLDataElement","HTMLDataListElement","HTMLModElement","HTMLDetailsElement","HTMLDialogElement","HTMLDivElement","HTMLDListElement","HTMLEmbedElement","HTMLFieldSetElement","HTMLFormElement","HTMLHeadingElement","HTMLHeadElement","HTMLHRElement","HTMLHtmlElement","HTMLIFrameElement","HTMLImageElement","HTMLInputElement","HTMLLabelElement","HTMLLegendElement","HTMLLIElement","HTMLLinkElement","HTMLMapElement","HTMLMenuElement","HTMLMetaElement","HTMLMeterElement","HTMLObjectElement","HTMLOListElement","HTMLOptGroupElement","HTMLOptionElement","HTMLOutputElement","HTMLParagraphElement","HTMLPictureElement","HTMLPreElement","HTMLProgressElement","HTMLScriptElement","HTMLSelectElement","HTMLSlotElement","HTMLSourceElement","HTMLStyleElement","HTMLTableElement","HTMLTableSectionElement","HTMLTableCellElement","HTMLTemplateElement","HTMLTextAreaElement","HTMLTimeElement","HTMLTitleElement","HTMLTableRowElement","HTMLTrackElement","HTMLUListElement","HTMLVideoElement","HTMLUnknownElement"];
  var EM = {}; for (var ei = 0; ei < E.length; ei++) EM[E[ei]] = true;
  var IFACE = {};
  function own(o, k, v, enumerable) { try { Object.defineProperty(o, k, { value: v, writable: true, enumerable: !!enumerable, configurable: true }); } catch (e) { try { o[k] = v; } catch (e2) {} } }
  function ensure(name) {
    var f = g[name];
    if (typeof f !== "function") {
      var raw = function () { throw new g.TypeError("Illegal constructor"); };
      f = raw;
      try { Object.defineProperty(f, "name", { value: name, configurable: true }); } catch (e) {}
      try { Object.defineProperty(g, name, { value: f, writable: true, enumerable: false, configurable: true }); } catch (e) { g[name] = f; }
    } else {
      try { Object.defineProperty(g, name, { value: f, writable: true, enumerable: false, configurable: true }); } catch (e) {}
    }
    if (!f.prototype || (typeof f.prototype !== "object" && typeof f.prototype !== "function")) f.prototype = {};
    return f;
  }
  function tagProto(proto, name, ctor) {
    try { Object.defineProperty(proto, Symbol.toStringTag, { value: name, configurable: true }); } catch (e) {}
    try { Object.defineProperty(proto, "constructor", { value: ctor, writable: true, enumerable: false, configurable: true }); } catch (e) {}
  }
  for (var i0 = 0; i0 < I.length; i0++) IFACE[I[i0][0]] = I[i0];
  for (var i1 = 0; i1 < I.length; i1++) ensure(I[i1][0]);
  var oldHtml = g.HTMLElement && g.HTMLElement.prototype;
  var newHtml = oldHtml || Object.create((g.Element && g.Element.prototype) || Object.prototype);
  if (!oldHtml) { try { Object.defineProperty(g.HTMLElement, "prototype", { value: newHtml, writable: false, enumerable: false, configurable: true }); } catch (e) { g.HTMLElement.prototype = newHtml; } }
  tagProto(newHtml, "HTMLElement", g.HTMLElement);
  for (var i2 = 0; i2 < I.length; i2++) {
    var nm = I[i2][0], par = I[i2][1], ctor = g[nm];
    if (par && typeof g[par] === "function" && ctor !== g[par]) Object.setPrototypeOf(ctor, g[par]);
    if (nm === "HTMLElement") continue;
    if (EM[nm]) {
      var parp = par && g[par] && g[par].prototype; if (!parp) parp = newHtml;
      var ep = ctor.prototype;
      if (!ep || ep === oldHtml || ep === (g.Element && g.Element.prototype)) {
        ep = Object.create(parp);
        try { Object.defineProperty(ctor, "prototype", { value: ep, writable: false, enumerable: false, configurable: true }); } catch (e) { ctor.prototype = ep; }
      } else {
        try { Object.setPrototypeOf(ep, parp); } catch (e) {}
      }
      tagProto(ep, nm, ctor);
    } else {
      var pp = par && g[par] && g[par].prototype;
      if (!pp) pp = Object.prototype;
      var cp = ctor.prototype;
      if (!cp) {
        cp = Object.create(pp);
        try { Object.defineProperty(ctor, "prototype", { value: cp, writable: false, enumerable: false, configurable: true }); } catch (e) { ctor.prototype = cp; }
      } else {
        try { Object.setPrototypeOf(cp, pp); } catch (e) {}
      }
      tagProto(cp, nm, ctor);
    }
  }
  for (var i3 = 0; i3 < I.length; i3++) {
    var c = g[I[i3][0]];
    if (!Object.prototype.hasOwnProperty.call(c, Symbol.hasInstance) && c[Symbol.hasInstance] !== Function.prototype[Symbol.hasInstance])
      Object.defineProperty(c, Symbol.hasInstance, { value: Function.prototype[Symbol.hasInstance], configurable: true });
  }
  function findDesc(o, n) { while (o) { var d = Object.getOwnPropertyDescriptor(o, n); if (d) return d; o = Object.getPrototypeOf(o); } return null; }
  function brand(o, owner) { if (owner === "Document") return !!o && o.nodeType === 9; if (owner === "Element") return !!o && (o.nodeType === 1 || o.nodeType === 9 || o.nodeType === 11); return o instanceof g[owner]; }
  function rebase(name, obj) {
    if (!g[name] || !obj) return;
    var native = Object.getPrototypeOf(obj);
    if (!native || native === Object.prototype) return;
    var np = Object.create(native);
    try { Object.defineProperty(g[name], "prototype", { value: np, writable: false, enumerable: false, configurable: true }); } catch (e) { g[name].prototype = np; }
    try { Object.setPrototypeOf(obj, np); } catch (e) {}
    tagProto(np, name, g[name]);
  }
  rebase("Document", g.document);
  rebase("Location", g.location);
  rebase("History", g.history);
  rebase("Navigator", g.navigator);
  rebase("CustomElementRegistry", g.customElements);
  try {
    var ifr = g.document && g.document.querySelectorAll ? g.document.querySelectorAll("iframe") : [];
    for (var fi = 0; fi < ifr.length; fi++) {
      try { var cd = ifr[fi].contentDocument; if (cd && (!cd.contentType || cd.contentType === "text/html")) Object.setPrototypeOf(cd, g.Document.prototype); } catch (e) {}
    }
  } catch (e) {}
  try { if (g.Document && g.Document.prototype && g.Node) Object.setPrototypeOf(Object.getPrototypeOf(g.Document.prototype), g.Node.prototype); } catch (e) {}
  function makeDefault(type) {
    if (!type) return undefined;
    var nullable = false;
    if (type.charAt(type.length - 1) === "?") { nullable = true; type = type.slice(0, -1); }
    if (type.indexOf(" or ") >= 0) return makeDefault(type.split(" or ")[0]);
    if (/^(DOMString|USVString|ByteString|CSSOMString)$/.test(type)) return nullable ? null : "";
    if (type === "boolean") return false;
    if (/^(byte|octet|short|unsigned|long|float|double|bigint|unrestricted)/.test(type)) return 0;
    if (type === "any") return undefined;
    if (type === "object") return null;
    if (type === "EventHandler" || /Callback$/.test(type) || type === "EventListener") return null;
    if (/^sequence</.test(type)) return [];
    if (/^record</.test(type)) return {};
    if (type === "DOMTokenList") return Object.create(g.DOMTokenList.prototype);
    if (type === "WindowProxy" || type === "Window") return g;
    if (type === "Document") return g.document;
    if (type === "Location") return g.location;
    if (type === "Date") return new Date(0);
    if (type === "Promise") return Promise.resolve();
    if (type === "ArrayBuffer") return new ArrayBuffer(0);
    if (g[type] && typeof g[type] === "function" && g[type].prototype) { try { return Object.create(g[type].prototype); } catch (e) {} }
    return nullable ? null : "";
  }
  function defineAttr(target, name, type, readonly, owner) {
    if (!name) return;
    if (owner === "Window" && /EventHandler$/.test(type)) {
      var wd = Object.getOwnPropertyDescriptor(target, name);
      if (wd && (!wd.configurable || wd.get || wd.set)) return;
      var handler = wd && typeof wd.value === "function" ? wd.value : null;
      var wget = function () { "use strict"; if (this != null && this !== g) throw new g.TypeError("Illegal invocation: "+name); return handler; };
      var wset = function (v) { "use strict"; if (this != null && this !== g) throw new g.TypeError("Illegal invocation: "+name); handler = typeof v === "function" ? v : null; };
      try { Object.defineProperty(wget, "name", { value: "get " + name, configurable: true }); Object.defineProperty(wset, "name", { value: "set " + name, configurable: true }); Object.defineProperty(target, name, { get: wget, set: wset, enumerable: true, configurable: true }); } catch (e) {}
      return;
    }
    var own = Object.getOwnPropertyDescriptor(target, name);
    if (own && own.get && own.get.__wgIdlAttr) return;
    if (own && /EventHandler$/.test(type)) {
      var ehg, ehs;
      if (own.get) {
        ehg = function () { if (target !== g && (this === target || !brand(this, owner))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); return own.get.call(this); };
        ehs = own.set;
      } else {
        ehg = function () { if (target !== g && (this === target || !brand(this, owner))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); var od = Object.getOwnPropertyDescriptor(this, name); return (od && "value" in od) ? od.value : null; };
        ehs = function (v) { if (target !== g && (this === target || !brand(this, owner))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); Object.defineProperty(this, name, { value: v, writable: true, enumerable: true, configurable: true }); };
      }
      try { Object.defineProperty(ehg, "name", { value: "get " + name, configurable: true }); } catch (e) {}
      if (ehs) { try { Object.defineProperty(ehs, "name", { value: "set " + name, configurable: true }); } catch (e) {} }
      try { Object.defineProperty(target, name, { get: ehg, set: ehs, enumerable: true, configurable: true }); } catch (e) {}
      return;
    }
    if (own && owner === "Window") return;
    var d = own || findDesc(Object.getPrototypeOf(target), name);
    if (d && d.get && d.get.__wgIdlAttr) return;
    if (d && (d.get || d.set)) {
      var gfn = function () { "use strict";
        if ((target === g && owner === "Window" && this !== g) || (target !== g && (this === target || !brand(this, owner)))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner);
        var r = d.get ? d.get.call(this) : undefined;
        if (r === undefined) return makeDefault(type);
        if (typeof r === "function" && type !== "EventHandler" && !/Callback$|EventListener/.test(type)) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner);
        return r;
      };
      try { Object.defineProperty(gfn, "name", { value: "get " + name, configurable: true }); } catch (e) {}
      gfn.__wgIdlAttr = true;
      var sfn = (!readonly && d.set) ? function (v) { "use strict"; if ((target === g && owner === "Window" && this !== g) || (target !== g && (this === target || !brand(this, owner)))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); if ((owner === "HTMLInputElement" || owner === "HTMLTextAreaElement") && (name === "maxLength" || name === "minLength") && Number(v) < 0) throw new g.DOMException("The value provided is negative.", "IndexSizeError"); if (owner === "HTMLInputElement" && name === "size" && Number(v) <= 0) throw new g.DOMException("The value provided is 0 or negative.", "IndexSizeError"); return d.set.call(this, v); } : undefined;
      if (sfn) { try { Object.defineProperty(sfn, "name", { value: "set " + name, configurable: true }); } catch (e) {} }
      try { Object.defineProperty(target, name, { get: gfn, set: sfn, enumerable: true, configurable: true }); } catch (e) {}
      return;
    }
    var gv = function () { "use strict"; if ((target === g && owner === "Window" && this !== g) || (target !== g && (this === target || !brand(this, owner)))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); return makeDefault(type); };
    try { Object.defineProperty(gv, "name", { value: "get " + name, configurable: true }); } catch (e) {}
    var sv = readonly ? undefined : function (v) { "use strict"; if ((target === g && owner === "Window" && this !== g) || (target !== g && (this === target || !brand(this, owner)))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner); };
    if (sv) { try { Object.defineProperty(sv, "name", { value: "set " + name, configurable: true }); } catch (e) {} }
    try { Object.defineProperty(target, name, { get: gv, set: sv, enumerable: true, configurable: true }); } catch (e) {}
  }
  function defineOp(target, name, required, owner) {
    if (!name || Object.prototype.hasOwnProperty.call(target, name)) return;
    var d = findDesc(Object.getPrototypeOf(target), name);
    var callParent = (d && typeof d.value === "function") ? d.value : null;
    var fn = function () { "use strict";
      if ((target === g && owner === "Window" && this !== g) || (target !== g && !brand(this, owner))) throw new g.TypeError("Illegal invocation: "+name+" owner="+owner);
      if (arguments.length < required) throw new g.TypeError("not enough arguments");
      if (callParent) return callParent.apply(this, arguments);
      return undefined;
    };
    try { Object.defineProperty(fn, "name", { value: name, configurable: true }); } catch (e) {}
    try { Object.defineProperty(fn, "length", { value: required, configurable: true }); } catch (e) {}
    try { Object.defineProperty(target, name, { value: fn, writable: true, enumerable: true, configurable: true }); } catch (e) {}
  }
  function defineConst(target, name, value) {
    if (Object.prototype.hasOwnProperty.call(target, name)) return;
    try { Object.defineProperty(target, name, { value: value, writable: false, enumerable: true, configurable: false }); } catch (e) {}
  }
  for (var i3 = 0; i3 < I.length; i3++) {
    var nm2 = I[i3][0], ms = I[i3][2] || [], ctor2 = g[nm2], src = I[i3][3];
    var target = (nm2 === "Window") ? g : ctor2.prototype;
    if (src !== "html.idl") continue;
    for (var mi = 0; mi < ms.length; mi++) {
      var m = ms[mi], kind = m[0], mn = m[1];
      if (kind === "a") {
        var at = m[4] ? ctor2 : target;
        defineAttr(at, mn, m[2], !!m[3], nm2);
        if (m[4]) defineAttr(ctor2.prototype, mn, m[2], !!m[3], nm2);
      } else if (kind === "o") {
        var ot = m[4] ? ctor2 : target;
        defineOp(ot, mn, m[3], nm2);
        if (m[4]) defineOp(ctor2.prototype, mn, m[3], nm2);
      } else if (kind === "c") {
        defineConst(ctor2, mn, m[2]);
        defineConst(ctor2.prototype, mn, m[2]);
      }
    }
  }
  (function () {
    var local = g.localStorage, session = g.sessionStorage, ctor = g.Storage, length = g.__wgStorageLength;
    if (!local || !session || !ctor || typeof length !== "function") return;
    var proto = ctor.prototype, names = ["key", "getItem", "setItem", "removeItem", "clear"], required = [1, 1, 2, 1, 0];
    var localMethods = {}, sessionMethods = {};
    for (var i = 0; i < names.length; i++) { localMethods[names[i]] = local[names[i]]; sessionMethods[names[i]] = session[names[i]]; }
    names.forEach(function (name, i) {
      var fn = function () { "use strict"; var method = this === local ? localMethods[name] : this === session ? sessionMethods[name] : null; if (!method) throw new g.TypeError("Illegal invocation"); if (arguments.length < required[i]) throw new g.TypeError("not enough arguments"); return method.apply(this, arguments); };
      Object.defineProperty(fn, "name", { value: name, configurable: true });
      Object.defineProperty(fn, "length", { value: required[i], configurable: true });
      Object.defineProperty(proto, name, { value: fn, writable: true, enumerable: true, configurable: true });
      delete local[name]; delete session[name];
    });
    var getter = function () { "use strict"; return length.call(this); };
    Object.defineProperty(getter, "name", { value: "get length", configurable: true });
    Object.defineProperty(proto, "length", { get: getter, enumerable: true, configurable: true });
    Object.setPrototypeOf(local, proto); Object.setPrototypeOf(session, proto);
    delete g.__wgStorageLength;
  })();
  if (g.__wgInstallElementRef) {
    g.__wgInstallElementRef(g.HTMLInputElement, "popoverTargetElement", "popovertarget");
    g.__wgInstallElementRef(g.HTMLButtonElement, "popoverTargetElement", "popovertarget");
    g.__wgInstallElementRef(g.HTMLButtonElement, "commandForElement", "commandfor");
    delete g.__wgInstallElementRef;
  }
  (function (g) {
  if (!g.NodeList || !g.Element || typeof Proxy !== 'function') return;
  var readers = new WeakMap(), lists = new WeakMap(), proto = g.NodeList.prototype;
  function read(list) {
    var fn = readers.get(list);
    if (!fn) throw new g.TypeError('Illegal invocation');
    return fn();
  }
  function indexKey(key) {
    if (typeof key !== 'string' || !/^(0|[1-9][0-9]*)$/.test(key)) return -1;
    var n = Number(key);
    return n < 4294967295 ? n : -1;
  }
  function iterator(list, kind) {
    var i = 0;
    return {
      next: function () {
        var values = read(list);
        if (i >= values.length) return { value: undefined, done: true };
        var n = i++;
        return { value: kind === 'keys' ? n : kind === 'entries' ? [n, values[n]] : values[n], done: false };
      },
      [Symbol.iterator]: function () { return this; }
    };
  }
  function define(name, value) {
    if (!Object.prototype.hasOwnProperty.call(proto, name))
      Object.defineProperty(proto, name, { value: value, writable: true, enumerable: true, configurable: true });
  }
  if (!Object.prototype.hasOwnProperty.call(proto, 'length')) {
    var lengthGetter = function () { return read(this).length; };
    Object.defineProperty(lengthGetter, 'name', { value: 'get length', configurable: true });
    Object.defineProperty(proto, 'length', {
      get: lengthGetter, enumerable: true, configurable: true
    });
  }
  define('item', function item(index) {
    var values = read(this);
    if (!arguments.length) throw new g.TypeError('not enough arguments');
    var n = Number(index) >>> 0;
    return n < values.length ? values[n] : null;
  });
  define('keys', function keys() { read(this); return iterator(this, 'keys'); });
  define('values', function values() { read(this); return iterator(this, 'values'); });
  define('entries', function entries() { read(this); return iterator(this, 'entries'); });
  var forEach = function forEach(callback, thisArg) {
    var values = read(this);
    if (typeof callback !== 'function') throw new g.TypeError('callback is not callable');
    for (var i = 0, len = values.length; i < len; i++) {
      values = read(this);
      if (i < values.length) callback.call(thisArg, values[i], i, this);
    }
  };
  Object.defineProperty(forEach, 'length', { value: 1, configurable: true });
  define('forEach', forEach);
  if (!Object.prototype.hasOwnProperty.call(proto, Symbol.iterator))
    Object.defineProperty(proto, Symbol.iterator, { value: proto.values, writable: true, configurable: true });

  function elements(root) {
    if (!root) return [];
    var out = [], all = root.querySelectorAll ? root.querySelectorAll('*') : [];
    if (root.nodeType === 1) out.push(root);
    for (var i = 0; i < all.length; i++) out.push(all[i]);
    return out;
  }
  function labelable(el) {
    if (!el || el.nodeType !== 1 || el.namespaceURI !== 'http://www.w3.org/1999/xhtml') return false;
    var tag = String(el.localName).toLowerCase();
    return tag === 'button' || tag === 'meter' || tag === 'output' || tag === 'progress' ||
      tag === 'select' || tag === 'textarea' ||
      (tag === 'input' && String(el.getAttribute('type') || '').toLowerCase() !== 'hidden');
  }
  function control(label, byId) {
    var id = label.getAttribute('for'), i, el;
    if (id !== null) {
      if (!id) return null;
      el = byId[id];
      return labelable(el) ? el : null;
    }
    var children = label.querySelectorAll('*');
    for (i = 0; i < children.length; i++) if (labelable(children[i])) return children[i];
    return null;
  }
  function labelsFor(el) {
    var all = elements(el.getRootNode()), out = [], byId = Object.create(null);
    for (var j = 0; j < all.length; j++) {
      var id = all[j].getAttribute('id');
      if (id && !Object.prototype.hasOwnProperty.call(byId, id)) byId[id] = all[j];
    }
    for (var i = 0; i < all.length; i++) {
      var label = all[i];
      if (label.namespaceURI === 'http://www.w3.org/1999/xhtml' &&
          String(label.localName).toLowerCase() === 'label' && control(label, byId) === el)
        out.push(label);
    }
    return out;
  }
  function listFor(el) {
    var old = lists.get(el);
    if (old) return old;
    var target = Object.create(proto), reader = function () { return labelsFor(el); };
    var list = new Proxy(target, {
      get: function (target, key, receiver) {
        var i = indexKey(key);
        if (i >= 0) return reader()[i];
        return Reflect.get(target, key, receiver);
      },
      has: function (target, key) {
        var i = indexKey(key);
        return i >= 0 ? i < reader().length : Reflect.has(target, key);
      },
      set: function (target, key, value, receiver) {
        return indexKey(key) >= 0 ? false : Reflect.set(target, key, value, receiver);
      },
      defineProperty: function (target, key, desc) {
        return indexKey(key) >= 0 ? false : Reflect.defineProperty(target, key, desc);
      },
      deleteProperty: function (target, key) {
        var i = indexKey(key);
        return i >= 0 ? i >= reader().length : Reflect.deleteProperty(target, key);
      },
      preventExtensions: function () { return false; },
      ownKeys: function (target) {
        var values = reader(), keys = [];
        for (var i = 0; i < values.length; i++) keys.push(String(i));
        return keys.concat(Reflect.ownKeys(target));
      },
      getOwnPropertyDescriptor: function (target, key) {
        var i = indexKey(key), values;
        if (i < 0) return Reflect.getOwnPropertyDescriptor(target, key);
        values = reader();
        return i < values.length ? { value: values[i], writable: false, enumerable: true, configurable: true } : undefined;
      }
    });
    readers.set(list, reader);
    lists.set(el, list);
    return list;
  }
  ['HTMLInputElement', 'HTMLButtonElement', 'HTMLSelectElement', 'HTMLTextAreaElement',
   'HTMLOutputElement', 'HTMLProgressElement', 'HTMLMeterElement'].forEach(function (name) {
    var ctor = g[name];
    if (!ctor || !ctor.prototype) return;
    var getter = function () {
      if (!(this instanceof ctor)) throw new g.TypeError('Illegal invocation');
      if (name === 'HTMLInputElement' && !labelable(this)) return null;
      return listFor(this);
    };
    Object.defineProperty(getter, 'name', { value: 'get labels', configurable: true });
    Object.defineProperty(ctor.prototype, 'labels', {
      get: getter, enumerable: true, configurable: true
    });
  });
}
)(g);
  (function (g) {
  var make = g.__wgMakeFilteredHTMLCollection;
  if (!g.Document || !g.Document.prototype || typeof make !== 'function') return;
  var proto = g.Document.prototype, cache = new WeakMap();
  var names = ['images', 'embeds', 'plugins', 'links', 'forms', 'scripts', 'anchors', 'applets'];
  var htmlNS = 'http://www.w3.org/1999/xhtml';
  function matches(el, name) {
    if (el.namespaceURI !== htmlNS) return false;
    var tag = String(el.localName);
    if (name === 'images') return tag === 'img';
    if (name === 'embeds') return tag === 'embed';
    if (name === 'links') return (tag === 'a' || tag === 'area') && el.hasAttribute('href');
    if (name === 'forms') return tag === 'form';
    if (name === 'scripts') return tag === 'script';
    if (name === 'anchors') return tag === 'a' && el.hasAttribute('name');
    return false;
  }
  names.forEach(function (name) {
    var old = Object.getOwnPropertyDescriptor(proto, name);
    var getter = function () {
      'use strict';
      if (!this || this.nodeType !== 9 || !Object.prototype.isPrototypeOf.call(proto, this))
        throw new g.TypeError('Illegal invocation');
      if (this.__frameId && old && old.get) return old.get.call(this);
      var doc = this, key = name === 'plugins' ? 'embeds' : name;
      var entries = cache.get(doc);
      if (!entries) { entries = Object.create(null); cache.set(doc, entries); }
      if (!entries[key]) entries[key] = make(doc, function (el) { return matches(el, key); });
      return entries[key];
    };
    Object.defineProperty(getter, 'name', { value: 'get ' + name, configurable: true });
    Object.defineProperty(proto, name, { get: getter, enumerable: true, configurable: true });
  });
  function isTag(el, name) {
    return el && el.nodeType === 1 && el.namespaceURI === htmlNS && el.localName === name;
  }
  function tableRows(table) {
    var heads = [], bodies = [], feet = [], children = table.childNodes;
    for (var i = 0; i < children.length; i++) {
      var child = children[i], group;
      if (isTag(child, 'thead')) group = heads;
      else if (isTag(child, 'tfoot')) group = feet;
      else if (isTag(child, 'tbody')) group = bodies;
      else if (isTag(child, 'tr')) { bodies.push(child); continue; }
      else continue;
      var rows = child.childNodes;
      for (var j = 0; j < rows.length; j++)
        if (isTag(rows[j], 'tr')) group.push(rows[j]);
    }
    return heads.concat(bodies, feet);
  }
  function install(ctorName, name, predicate, collect) {
    var ctor = g[ctorName];
    if (!ctor || !ctor.prototype) return;
    var collections = new WeakMap();
    var getter = function () {
      'use strict';
      if (!(this instanceof ctor)) throw new g.TypeError('Illegal invocation');
      var value = collections.get(this), root = this;
      if (!value) {
        value = make(root, function (el) { return predicate(el, root); }, collect);
        collections.set(root, value);
      }
      return value;
    };
    Object.defineProperty(getter, 'name', { value: 'get ' + name, configurable: true });
    Object.defineProperty(ctor.prototype, name, { get: getter, enumerable: true, configurable: true });
  }
  install('HTMLMapElement', 'areas', function (el) { return isTag(el, 'area'); });
  install('HTMLDataListElement', 'options', function (el) { return isTag(el, 'option'); });
  install('HTMLTableElement', 'tBodies', function (el, root) {
    return el.parentNode === root && isTag(el, 'tbody');
  });
  install('HTMLTableElement', 'rows', function () { return true; }, tableRows);
  install('HTMLTableSectionElement', 'rows', function (el, root) {
    return el.parentNode === root && isTag(el, 'tr');
  });
  install('HTMLTableRowElement', 'cells', function (el, root) {
    return el.parentNode === root && (isTag(el, 'td') || isTag(el, 'th'));
  });
  var markHTMLDDA = g.__wgMarkHTMLDDA;
  delete g.__wgMarkHTMLDDA;
  if (typeof markHTMLDDA === 'function' && g.HTMLAllCollection) {
    var allProto = g.HTMLAllCollection.prototype, allCache = new WeakMap(), allStates = new WeakMap();
    var namedTags = ['a', 'button', 'form', 'iframe', 'img', 'input', 'map', 'meta',
                     'object', 'select', 'textarea'];
    function state(value) {
      var result = allStates.get(value);
      if (!result) throw new g.TypeError('Illegal invocation');
      return result;
    }
    function indexName(name) {
      return /^(0|[1-9][0-9]*)$/.test(name) && Number(name) < 4294967295;
    }
    function namedMatch(el, name) {
      if (el.id && String(el.id) === name) return true;
      return el.namespaceURI === htmlNS && namedTags.indexOf(el.localName) >= 0 &&
             el.getAttribute('name') === name;
    }
    function namedResult(doc, name) {
      if (!name) return null;
      var values = make(doc, function (el) { return namedMatch(el, name); });
      if (values.length === 0) return null;
      return values.length === 1 ? values[0] : values;
    }
    function toName(value) {
      if (typeof value === 'symbol') throw new g.TypeError('invalid name');
      return String(value);
    }
    function item(doc, value) {
      if (value === undefined) return null;
      var name = toName(value);
      if (indexName(name)) {
        var result = make(doc, function () { return true; })[Number(name)];
        return result === undefined ? null : result;
      }
      return namedResult(doc, name);
    }
    var allLength = function () { return state(this).elements.length; };
    var allItem = function () { return item(state(this).doc, arguments[0]); };
    var allNamedItem = function (name) {
      var doc = state(this).doc;
      if (!arguments.length) throw new g.TypeError('name required');
      return namedResult(doc, toName(name));
    };
    Object.defineProperty(allLength, 'name', { value: 'get length', configurable: true });
    Object.defineProperty(allItem, 'name', { value: 'item', configurable: true });
    Object.defineProperty(allNamedItem, 'name', { value: 'namedItem', configurable: true });
    Object.defineProperty(allProto, 'length', {
      get: allLength, enumerable: true, configurable: true
    });
    Object.defineProperty(allProto, 'item', {
      value: allItem, writable: true, enumerable: true, configurable: true
    });
    Object.defineProperty(allProto, 'namedItem', {
      value: allNamedItem, writable: true, enumerable: true, configurable: true
    });
    function createAll(doc) {
      var elements = make(doc, function () { return true; });
      var target = (...args) => item(doc, args[0]);
      delete target.length;
      delete target.name;
      Object.setPrototypeOf(target, allProto);
      var proxy = new Proxy(target, {
        get: function (t, key, receiver) {
          if (typeof key === 'string') {
            if (indexName(key)) return elements[Number(key)];
            if (!(key in t)) {
              var value = namedResult(doc, key);
              if (value !== null) return value;
            }
          }
          return Reflect.get(t, key, receiver);
        },
        has: function (t, key) {
          if (typeof key === 'string') {
            if (indexName(key)) return Number(key) < elements.length;
            if (!(key in t) && namedResult(doc, key) !== null) return true;
          }
          return key in t;
        },
        ownKeys: function (t) {
          var keys = [], seen = Object.create(null);
          for (var i = 0; i < elements.length; i++) keys.push(String(i));
          Reflect.ownKeys(t).forEach(function (key) { if (keys.indexOf(key) < 0) keys.push(key); });
          for (var j = 0; j < elements.length; j++) {
            var el = elements[j], names = [el.id];
            if (el.namespaceURI === htmlNS && namedTags.indexOf(el.localName) >= 0)
              names.push(el.getAttribute('name'));
            names.forEach(function (name) {
              if (name && !indexName(String(name)) && !seen[name]) {
                seen[name] = true;
                if (keys.indexOf(String(name)) < 0) keys.push(String(name));
              }
            });
          }
          return keys;
        },
        getOwnPropertyDescriptor: function (t, key) {
          if (typeof key === 'string') {
            if (indexName(key) && Number(key) < elements.length)
              return { value: elements[Number(key)], writable: true, enumerable: true, configurable: true };
            if (!indexName(key) && !(key in t)) {
              var value = namedResult(doc, key);
              if (value !== null)
                return { value: value, writable: true, enumerable: false, configurable: true };
            }
          }
          return Object.getOwnPropertyDescriptor(t, key);
        },
        set: function (t, key, value, receiver) {
          if (typeof key === 'string' && indexName(key)) return false;
          return Reflect.set(t, key, value, receiver);
        }
      });
      allStates.set(proxy, { doc: doc, elements: elements });
      return markHTMLDDA(proxy);
    }
    delete g.document.all;
    var allGetter = function () {
        'use strict';
        if (!this || this.nodeType !== 9 || !Object.prototype.isPrototypeOf.call(proto, this))
          throw new g.TypeError('Illegal invocation');
        if (!allCache.has(this)) allCache.set(this, createAll(this));
        return allCache.get(this);
    };
    Object.defineProperty(allGetter, 'name', { value: 'get all', configurable: true });
    Object.defineProperty(proto, 'all', { get: allGetter, enumerable: true, configurable: true });
  }
  delete g.__wgMakeFilteredHTMLCollection;
}
)(g);
  function splitAbs(s) {
    s = String(s == null ? "" : s);
    var m = /^([a-zA-Z][a-zA-Z0-9+.\-]*:)/.exec(s);
    var protocol = m ? m[1] : "";
    var rest = m ? s.slice(protocol.length) : s;
    var host = "", pathname = rest;
    if (rest.slice(0, 2) === "//") { var end = rest.indexOf("/", 2); if (end < 0) end = rest.length; host = rest.slice(2, end); pathname = rest.slice(end); }
    var hash = "", search = "";
    var h = pathname.indexOf("#"); if (h >= 0) { hash = pathname.slice(h); pathname = pathname.slice(0, h); }
    var q = pathname.indexOf("?"); if (q >= 0) { search = pathname.slice(q); pathname = pathname.slice(0, q); }
    var hostname = host, port = "";
    var c = host.lastIndexOf(":"); if (c > 0) { hostname = host.slice(0, c); port = host.slice(c + 1); }
    var origin = protocol === "file:" ? protocol + "//" : protocol + (host ? "//" + host : "");
    return { protocol: protocol, host: host, hostname: hostname, port: port, pathname: pathname, search: search, hash: hash, origin: origin, username: "", password: "" };
  }
  var urlParts = [["protocol","protocol"],["username","username"],["password","password"],["host","host"],["hostname","hostname"],["port","port"],["pathname","pathname"],["search","search"],["hash","hash"],["origin","origin"]];
  var urlCtors = ["HTMLAnchorElement", "HTMLAreaElement"];
  for (var ui2 = 0; ui2 < urlCtors.length; ui2++) {
    var uc = g[urlCtors[ui2]]; if (!uc || !uc.prototype) continue;
    for (var up = 0; up < urlParts.length; up++) {
      (function (proto, part, ctor) {
        try {
          var ug = function () { if (!(this instanceof ctor)) throw new g.TypeError("Illegal invocation: "+part[0]); var p = splitAbs(this.href); var v = p[part[1]]; return v === undefined ? "" : v; };
          var us = function (v) { if (!(this instanceof ctor)) throw new g.TypeError("Illegal invocation: "+part[0]); var p = splitAbs(this.href); p[part[1]] = v; this.href = p.protocol + (p.host ? "//" + p.host : (p.protocol === "file:" ? "//" : "")) + p.pathname + p.search + p.hash; };
          try { Object.defineProperty(ug, "name", { value: "get " + part[0], configurable: true }); } catch (e) {}
          try { Object.defineProperty(us, "name", { value: "set " + part[0], configurable: true }); } catch (e) {}
          Object.defineProperty(proto, part[0], { get: ug, set: us, enumerable: true, configurable: true });
        } catch (e) {}
      })(uc.prototype, urlParts[up], uc);
    }
  }
  var urlReflect = [["HTMLFormElement","action","action"],["HTMLInputElement","formAction","formaction"],["HTMLButtonElement","formAction","formaction"],["HTMLInputElement","src","src"]];
  for (var ur = 0; ur < urlReflect.length; ur++) {
    (function (ctorName, idlName, attrName) {
      var cp = g[ctorName] && g[ctorName].prototype; if (!cp) return;
      try {
        var urg = function () {
          if (!(this instanceof g[ctorName])) throw new g.TypeError("Illegal invocation: "+idlName);
          var raw = this.getAttribute(attrName), doc = this.ownerDocument || g.document;
          if (raw == null || raw === "") { if (idlName !== "src") return doc.URL; if (raw == null) return ""; }
          var base = doc.baseURI || doc.URL || (doc.defaultView && doc.defaultView.location && doc.defaultView.location.href) || "";
          return g.__wgResolveReflectedURL(String(raw), String(base));
        };
        var urs = function (v) { if (!(this instanceof g[ctorName])) throw new g.TypeError("Illegal invocation: "+idlName); this.setAttribute(attrName, v); };
        try { Object.defineProperty(urg, "name", { value: "get " + idlName, configurable: true }); } catch (e) {}
        try { Object.defineProperty(urs, "name", { value: "set " + idlName, configurable: true }); } catch (e) {}
        Object.defineProperty(cp, idlName, { get: urg, set: urs, enumerable: true, configurable: true });
      } catch (e) {}
    })(urlReflect[ur][0], urlReflect[ur][1], urlReflect[ur][2]);
  }
  if (g.HTMLMetaElement && g.HTMLMetaElement.prototype) {
    var metaContentGet = function () { if (!(this instanceof g.HTMLMetaElement)) throw new g.TypeError("Illegal invocation: content"); var value = this.getAttribute("content"); return value === null ? "" : value; };
    var metaContentSet = function (value) { if (!(this instanceof g.HTMLMetaElement)) throw new g.TypeError("Illegal invocation: content"); if (typeof value === "symbol") throw new g.TypeError("invalid content"); this.setAttribute("content", String(value)); };
    Object.defineProperty(metaContentGet, "name", { value: "get content", configurable: true });
    Object.defineProperty(metaContentSet, "name", { value: "set content", configurable: true });
    Object.defineProperty(g.HTMLMetaElement.prototype, "content", { get: metaContentGet, set: metaContentSet, enumerable: true, configurable: true });
  }
  try {
    if (!g.Option && g.HTMLOptionElement && g.HTMLOptionElement.prototype) {
      g.Option = function Option(text, value, defaultSelected, selected) { var el = g.document.createElement("option"); if (arguments.length > 0) el.text = String(text); if (arguments.length > 1) el.value = String(value); if (arguments.length > 2) el.defaultSelected = !!defaultSelected; if (arguments.length > 3) el.selected = !!selected; return el; };
      try { Object.defineProperty(g.Option, "length", { value: 0, configurable: true }); } catch (e) {}
      try { Object.defineProperty(g.Option, "prototype", { value: g.HTMLOptionElement.prototype, writable: false, enumerable: false, configurable: false }); } catch (e) {}
      try { Object.defineProperty(g, "Option", { value: g.Option, writable: true, enumerable: false, configurable: true }); } catch (e) {}
    }
    if (!g.Image && g.HTMLImageElement && g.HTMLImageElement.prototype) {
      g.Image = function Image(width, height) { var el = g.document.createElement("img"); if (arguments.length > 0) el.width = width; if (arguments.length > 1) el.height = height; return el; };
      try { Object.defineProperty(g.Image, "length", { value: 0, configurable: true }); } catch (e) {}
      try { Object.defineProperty(g.Image, "prototype", { value: g.HTMLImageElement.prototype, writable: false, enumerable: false, configurable: false }); } catch (e) {}
      try { Object.defineProperty(g, "Image", { value: g.Image, writable: true, enumerable: false, configurable: true }); } catch (e) {}
    }
  } catch (e) {}
  try {
    if (!g.Audio && g.HTMLAudioElement && g.HTMLAudioElement.prototype) {
      g.Audio = function Audio(src) { var el = g.document.createElement("audio"); if (arguments.length > 0) el.src = src; return el; };
      try { Object.defineProperty(g.Audio, "length", { value: 0, configurable: true }); } catch (e) {}
      try { Object.defineProperty(g.Audio, "prototype", { value: g.HTMLAudioElement.prototype, writable: false, enumerable: false, configurable: false }); } catch (e) {}
      try { Object.defineProperty(g, "Audio", { value: g.Audio, writable: true, enumerable: false, configurable: true }); } catch (e) {}
    }
  } catch (e) {}
  for (var i4 = 0; i4 < I.length; i4++) {
    var c4 = g[I[i4][0]];
    try { Object.defineProperty(c4, "prototype", { value: c4.prototype, writable: false, enumerable: false, configurable: false }); } catch (e) {}
  }
  try { if (g.Window && g.Window.prototype) { Object.setPrototypeOf(g, g.Window.prototype); tagProto(g, "Window", g.Window); } } catch (e) {}
  function wire(el, name) {
    if (!el || el.nodeType !== 1) return el;
    var lname = String(name || el.localName || el.tagName || "").toLowerCase();
    var iface = T[lname] || "HTMLUnknownElement";
    var p = g[iface] && g[iface].prototype;
    if (p) { try { Object.setPrototypeOf(el, p); } catch (e) {} }
    try { if (el.dataset && g.DOMStringMap && g.DOMStringMap.prototype) Object.setPrototypeOf(el.dataset, g.DOMStringMap.prototype); } catch (e) {}
    return el;
  }
  g.__wgWireHTMLInterface = wire;
  try {
    ["Text","Comment","CharacterData","CDATASection","ProcessingInstruction","DocumentFragment","DocumentType"].forEach(function (name) {
      var ctor = g[name]; if (!ctor || !ctor.prototype) return;
      Object.defineProperty(ctor.prototype, "remove", {
        value: function () { if (g.__wgRemoveNode) return g.__wgRemoveNode.call(this); },
        writable: true, enumerable: true, configurable: true
      });
    });
  } catch (e) {}
  try {
    if (!g.DOMStringMap) {
      g.DOMStringMap = function DOMStringMap() { throw new g.TypeError("Illegal constructor"); };
      Object.defineProperty(g.DOMStringMap, "prototype", { value: Object.create(g.Object.prototype), writable: false, enumerable: false, configurable: false });
      Object.defineProperty(g.DOMStringMap.prototype, "constructor", { value: g.DOMStringMap, writable: true, enumerable: false, configurable: true });
      Object.defineProperty(g.DOMStringMap, "length", { value: 0, writable: false, enumerable: false, configurable: true });
    }
    T.listing = "HTMLPreElement"; T.xmp = "HTMLPreElement";
  } catch (e) {}
  try {
    var nativeCreate = g.document.createElement;
    g.document.createElement = function (name) {
      var el = nativeCreate.call(this, name);
      if (!el.__ceU) wire(el, name);
      if (String(name).toLowerCase() === "input") {
        var drop = ["maxLength", "minLength", "size", "src"];
        for (var di = 0; di < drop.length; di++) { try { delete el[drop[di]]; } catch (e) {} }
      }
      return el;
    };
  } catch (e) {}
  function wireCtx(obj, kind) {
    if (!obj) return obj;
    var cn = (kind === "2d") ? "CanvasRenderingContext2D" : (kind === "webgl2" ? "WebGL2RenderingContext" : (kind === "webgl" || kind === "experimental-webgl" ? "WebGLRenderingContext" : null));
    if (cn && g[cn] && g[cn].prototype) { try { Object.setPrototypeOf(obj, g[cn].prototype); } catch (e) {} }
    return obj;
  }
  try {
    var hc = g.HTMLCanvasElement && g.HTMLCanvasElement.prototype.getContext;
    if (hc) { Object.defineProperty(g.HTMLCanvasElement.prototype, "getContext", { value: function () { return wireCtx(hc.apply(this, arguments), arguments[0]); }, writable: true, configurable: true }); }
  } catch (e) {}
  try {
    var oc = g.OffscreenCanvas && g.OffscreenCanvas.prototype.getContext;
    if (oc) { Object.defineProperty(g.OffscreenCanvas.prototype, "getContext", { value: function () { return wireCtx(oc.apply(this, arguments), arguments[0]); }, writable: true, configurable: true }); }
  } catch (e) {}
  try {
    var root = g.document.documentElement;
    if (root) wire(root, "html");
    if (g.document.head) wire(g.document.head, "head");
    if (g.document.body) wire(g.document.body, "body");
    var all = g.document.querySelectorAll("*");
    for (var ai = 0; ai < all.length; ai++) wire(all[ai], all[ai].localName || all[ai].tagName);
  } catch (e) {}
  try { if (g.document && g.Document) Object.setPrototypeOf(g.document, g.Document.prototype); } catch (e) {}
  try { Object.defineProperty(g.Document.prototype, "URL", { get: function () { var view = this.defaultView; return view && view.location ? String(view.location.href) : String(this.documentURI || "about:blank"); }, configurable: true }); } catch (e) {}
  try { Object.defineProperty(g.Document.prototype, "baseURI", { get: function () { var url = this.URL, nodes = this.querySelectorAll ? this.querySelectorAll("base[href]") : [], el = null; for (var i = 0; i < nodes.length; i++) { if (nodes[i].namespaceURI === "http://www.w3.org/1999/xhtml") { el = nodes[i]; break; } } if (!el) return url; var resolved = g.__wgResolveReflectedURL(el.getAttribute("href"), url, true); return resolved === null || /^(data|javascript):/i.test(resolved) ? url : resolved; }, configurable: true }); } catch (e) {}
  function clearDocUrlOwn(d) { if (!d) return; try { delete d.URL; } catch (e) {} try { delete d.baseURI; } catch (e) {} }
  clearDocUrlOwn(g.document);
  try { for (var ci = 0; ci < ifr.length; ci++) clearDocUrlOwn(ifr[ci].contentDocument); } catch (e) {}
  try {
    var ifp = g.HTMLIFrameElement && g.HTMLIFrameElement.prototype;
    var cdDesc = ifp ? (Object.getOwnPropertyDescriptor(ifp, "contentDocument") || findDesc(Object.getPrototypeOf(ifp), "contentDocument")) : null;
    if (ifp && cdDesc && cdDesc.get) {
      Object.defineProperty(ifp, "contentDocument", { get: function () { var d = cdDesc.get.call(this); if (d && (!d.contentType || d.contentType === "text/html")) { try { Object.setPrototypeOf(d, g.Document.prototype); clearDocUrlOwn(d); } catch (e) {} } if (!d && !this.hasAttribute("src")) { try { if (!this.__wgAboutDoc) this.__wgAboutDoc = g.document.implementation.createHTMLDocument(""); d = this.__wgAboutDoc; } catch (e) {} } return d; }, configurable: true });
    }
  } catch (e) {}
  try { if (g.location && g.Location) Object.setPrototypeOf(g.location, g.Location.prototype); } catch (e) {}
  try { if (g.history && g.History) Object.setPrototypeOf(g.history, g.History.prototype); } catch (e) {}
  try { if (g.navigator && g.Navigator) Object.setPrototypeOf(g.navigator, g.Navigator.prototype); } catch (e) {}
  try { if (g.customElements && g.CustomElementRegistry) Object.setPrototypeOf(g.customElements, g.CustomElementRegistry.prototype); } catch (e) {}
})(globalThis);
)IDLJS";
