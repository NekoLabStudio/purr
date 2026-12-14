#pragma once

#include "scene/main/node.h"

class PurrAppWatcher : public Node {
	GDCLASS(PurrAppWatcher, Node);

	static bool added;
	double elapsed = 0;

protected:
	void _notification(int p_what);

public:
	static void ensure();
};
