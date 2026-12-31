// engine-free checks of the neural network
#include <cassert>
#include <cstdio>
#include "../coach.hpp"
using namespace ch;
int main() {
	nn::Input x{};
	double sum = 0;
	for (float p : nn::trained().forward(x)) sum += p;
	assert(std::fabs(sum - 1) < 1e-4);
	assert(!nn::supported(x, nn::IGNORED) && !nn::supported(x, nn::ALLOWED) && !nn::supported(x, nn::MISSED));
	x[25] = 1; // material is lost: never "positional"
	assert(!nn::supported(x, nn::POSITIONAL) && nn::supported(x, nn::ALLOWED));
	nn::setProbe(x, nn::MISSED);
	assert(x[44 + nn::MISSED] == 1 && x[44] == 0);
	puts("nn tests passed");
}
