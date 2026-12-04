// Copyright 2026 Jan Niklas Hasse <jhasse@bixense.com>
// For conditions of distribution and use, see copyright notice in LICENSE.txt

#include "../jngl/Container.hpp"
#include "../jngl/Widget.hpp"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <functional>
#include <new>
#include <utility>

namespace {

/// Counts how often it has been stepped and optionally calls \a onStep every time
class CountingWidget : public jngl::Widget {
public:
	explicit CountingWidget(int& steps, std::function<void()> onStep = {})
	: jngl::Widget(jngl::Vec2(0, 0)), steps(steps), onStep(std::move(onStep)) {
	}

	Action step() override {
		++steps;
		if (onStep) {
			onStep();
		}
		return Action::NONE;
	}

	void drawSelf(jngl::Mat3 /*modelview*/) const override {
	}

private:
	int& steps;
	std::function<void()> onStep;
};

/// Every instance lives at the same address (so only one can exist at a time). This way a test can
/// rely on a new widget getting the address of a destroyed one, which is likely but not guaranteed
/// with a normal allocator.
class SameAddressWidget : public CountingWidget {
public:
	using CountingWidget::CountingWidget;

	static void* operator new(std::size_t size);
	static void operator delete(void* ptr);
};

alignas(SameAddressWidget) std::array<std::byte, sizeof(SameAddressWidget)> storage;
bool storageInUse = false;

void* SameAddressWidget::operator new(const std::size_t size) {
	if (storageInUse || size > storage.size()) {
		throw std::bad_alloc();
	}
	storageInUse = true;
	return storage.data();
}

void SameAddressWidget::operator delete(void* /*ptr*/) {
	storageInUse = false;
}

} // namespace

TEST_CASE("Container::removeWidget") {
	jngl::Container container;

	SECTION("a new widget may reuse the address of a removed one") {
		int firstSteps = 0;
		jngl::Widget* const first = container.addWidget<SameAddressWidget>(firstSteps);
		// We aren't inside of Container::step, so the widget gets destroyed right away:
		container.removeWidget(first);
		REQUIRE_FALSE(storageInUse);

		// This widget has nothing to do with the removed one, it just gets the same address:
		int secondSteps = 0;
		container.addWidget<SameAddressWidget>(secondSteps);

		container.step();
		container.step();
		container.step();
		CHECK(firstSteps == 0);
		CHECK(secondSteps == 3);
	}

	SECTION("during step") {
		int victimSteps = 0;
		jngl::Widget* const victim = container.addWidget<CountingWidget>(victimSteps);
		int removerSteps = 0;
		container.addWidget<CountingWidget>(removerSteps, [&] {
			if (removerSteps == 2) {
				container.removeWidget(victim);
			}
		});

		container.step();
		container.step(); // victim is stepped before it gets removed
		container.step();
		CHECK(removerSteps == 3);
		CHECK(victimSteps == 2);
	}

	SECTION("widget that has been added during the previous step") {
		int addedSteps = 0;
		jngl::Widget* added = nullptr;
		int adderSteps = 0;
		container.addWidget<CountingWidget>(adderSteps, [&] {
			if (adderSteps == 1) {
				added = container.addWidget<CountingWidget>(addedSteps);
			}
		});

		container.step();
		REQUIRE(added != nullptr);
		container.removeWidget(added); // it hasn't been stepped yet and never should be
		container.step();
		container.step();
		CHECK(adderSteps == 3);
		CHECK(addedSteps == 0);
	}

	SECTION("widget that has been added during the same step") {
		int addedSteps = 0;
		int adderSteps = 0;
		container.addWidget<CountingWidget>(adderSteps, [&] {
			if (adderSteps == 1) {
				container.removeWidget(container.addWidget<CountingWidget>(addedSteps));
			}
		});

		container.step();
		container.step();
		container.step();
		CHECK(adderSteps == 3);
		CHECK(addedSteps == 0);
	}
}
