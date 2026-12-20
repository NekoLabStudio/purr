import Foundation

@main
struct Test {
	@MainActor
	static func main() {
		guard #available(macOS 12, *) else { return }
		precondition(!PurrSharePlay.eligible())
		precondition(PurrSharePlay.details().isEmpty)
		precondition(!PurrSharePlay.join())
		precondition(!PurrSharePlay.leave(false))
		var errors: [String] = []
		PurrSharePlay.activate("game", title: "Game") { code, _, _ in errors.append(code) }
		PurrSharePlay.send(Data([1]), recipient: "") { code, _, _ in errors.append(code) }
		precondition(errors == ["ineligible", "not_joined"])
		PurrSharePlay.stop()
	}
}
