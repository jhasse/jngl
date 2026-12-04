// Copyright 2020-2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt
#include "Container.hpp"

#include "Finally.hpp"
#include "Widget.hpp"
#include "matrix.hpp"

namespace jngl {

void Container::step() {
	for (auto& widget : needToAdd) {
		widgets.emplace_back(std::move(widget));
	}
	needToAdd.clear();
	++iterating;
	{
		Finally _([this]() { --iterating; });
		for (const auto& widget : widgets) {
			switch (widget->step()) {
			case Widget::Action::NONE:
			case Widget::Action::REQUEST_FOCUS:
				break;
			case Widget::Action::REMOVE:
				needToRemove.insert(widget.get());
				break;
			}
		}
	}
	for (const auto widget : needToRemove) {
		std::erase_if(widgets,
		              [widget](const std::unique_ptr<Widget>& p) { return p.get() == widget; });
	}
	needToRemove.clear();
}

void Container::draw() const {
	for (const auto& widget : widgets) {
		widget->draw(modelview());
	}
}

Widget* Container::addWidget(std::unique_ptr<Widget> w) {
	if (iterating == 0) {
		widgets.emplace_back(std::move(w));
		return widgets.back().get();
	}
	needToAdd.emplace_back(std::move(w));
	return needToAdd.back().get();
}

void Container::removeWidget(Widget* const widget) {
	const auto isWidget = [widget](const std::unique_ptr<Widget>& p) { return p.get() == widget; };
	// needToAdd is never iterated over while Widgets are stepped, so we can always erase from it:
	if (std::erase_if(needToAdd, isWidget) > 0) {
		return;
	}
	if (iterating == 0) {
		std::erase_if(widgets, isWidget);
	} else {
		// Only remember Widgets that are still alive: The pointer of a destroyed Widget would
		// also match a new Widget that happens to get the same address.
		needToRemove.insert(widget);
	}
}

} // namespace jngl
