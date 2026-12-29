// beigebox-proxy: the web proxy (Proxy.swift) as a program for the Mac
//
// Usage: beigebox-proxy [--port 8765] [--memory <MB>] [--watch-parent]

import Foundation

var watchParent = false

do {
	var args = CommandLine.arguments.dropFirst().makeIterator()
	while let a = args.next() {
		switch a {
		case "--port": if let v = args.next(), let p = UInt16(v) { port = p }
		case "--memory": if let v = args.next(), let m = Int(v) { memoryMB = m }
		case "--watch-parent": watchParent = true
		case "--verbose": verbose = true
		default: break
		}
	}
}

signal(SIGPIPE, SIG_IGN)

// After a forced restart, the old Mac's last proxy takes a moment to notice and quit
var listener = openListener()
for _ in 0..<20 where listener < 0 && errno == EADDRINUSE {
	usleep(250_000)
	listener = openListener()
}
guard listener >= 0 else {
	FileHandle.standardError.write("beigebox-proxy: port \(port) is in use; the web proxy is not running\n".data(using: .utf8)!)
	exit(0)
}
log("listening on 127.0.0.1:\(port)")

if watchParent {
	// Quit when Beige Box quits
	let parent = getppid()
	Thread.detachNewThread {
		while true {
			sleep(2)
			if getppid() != parent { exit(0) }
		}
	}
}

while true {
	let fd = accept(listener, nil, nil)
	if fd < 0 { continue }
	Thread.detachNewThread { handle(fd) }
}
