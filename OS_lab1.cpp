#include <iostream>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <string>

using namespace std;

class Event {
public:
	long id;
	string data;
	Event(long i, string d) {
		if (i > 0) { id = i; data = d; }
		else {
			cout << "Ошибка создания объекта. ID не может быть отрицателен.";
			exit;
		}
	}
	~Event() { cout << "Объект " << id << "удален.\n"; }
	Event operator=(Event& event) {

	}
};

class Monitor {
private:
	mutex mtx;
	condition_variable cv;
	bool ready = false;
	bool stop = false;
	Event* ev = NULL;
public:
	void Provider(Event* event) {
		unique_lock<mutex> lock(mtx);
		cv.wait(lock, [this] {return !ready || stop;});
		if (stop) return;
		ev = event;
		ready = true;
		cout << "Событие " << ev->id << " отправленно\n";
		cv.notify_one();
	}
	void Consumer() {
		unique_lock<mutex> lock(mtx);
		cv.wait(lock, [this] {return ready || stop;});
		if (stop && !ready) return;
		Event* event = ev;
		ready = false;
		cout << "Событие " << event->id << " получено\n";
		cv.notify_one();
		lock.unlock();
		cout << "Обработка данных: " << event->data << "\n";
		delete(event);
	}
	void Finish() {
		unique_lock<mutex> lock(mtx);
		stop = true;
		cv.notify_all();
	}
};

Monitor monic;
int countFiles = 10;

void Provide() {
	for (int i = 1; i <= countFiles; ++i) {
		this_thread::sleep_for(chrono::seconds(1));
		Event* event = new Event(i, "Какие-то очень важные данные N" + to_string(i));
		monic.Provider(event);
	}
}
void Consume() {
	for (int i = 0; i < countFiles; ++i) {
		monic.Consumer();
	}
}

int main(){
	setlocale(LC_ALL, "Russian");
	thread prov(Provide);
	thread cons(Consume);
	
	prov.join();
	cons.join();

	monic.Finish();

	return 0;
}

