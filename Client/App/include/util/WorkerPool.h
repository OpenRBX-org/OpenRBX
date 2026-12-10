#ifndef UTIL_WORKERPOOL_H
#define UTIL_WORKERPOOL_H

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace RBX {

class WorkerPool
{
public:
	static WorkerPool& singleton();

	int getNumThreads() const { return (int) workers.size() + 1; }

	template <class F>
	void parallelFor(int count, int blockSize, F& function)
	{
		parallelFor(
			count,
			blockSize,
			[](void* context, int begin, int end) { (*static_cast<F*>(context))(begin, end); },
			&function
		);
	}

private:
	using Task = void (*)(void* context, int begin, int end);

	WorkerPool();
	~WorkerPool();

	void parallelFor(int count, int blockSize, Task task, void* context);
	void run(int index);
	void work(int index);

	std::vector<std::thread> workers;
	std::unique_ptr<std::atomic<unsigned long long>[]> blockClaims;
	int blockCapacity;
	unsigned long long sequence;
	std::atomic<unsigned int> generation;
	std::atomic<int> active;
	std::atomic<bool> busy;
	bool quit;
	Task task;
	void* context;
	int count;
	int blockSize;
	int numBlocks;
};

} // namespace RBX

#endif // UTIL_WORKERPOOL_H
