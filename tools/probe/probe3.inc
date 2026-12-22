	// Shared by the third run's missions; install3.ps1 pastes it in place of "//@include probe3.inc"
	// inside the mission object. It keeps numbered persons (mP), vehicles (mV) and objects (mO),
	// logs where each switched-on one is every tick it moved, logs every callback the engine makes,
	// and ends the mission. Positions, life and energy are in tenths, angles in thousandths.
	//
	//   S p3 <tick> <x> <y> <z> n <actions>     person 3; v and o for vehicles and objects
	//   R v3 <tick> <r00> <r01> <r02> <r10> ... its rotation, when it changed
	//   L p3 <tick> life .. health .. flags     every half second

	int mT0;
	int mUpd;
	int mStep;
	int mActLog;
	int mCollLog;
	int mMoveLog;
	int mTrigLog;
	int mShotLog;
	int mFin;
	int mEndSeen;
	bool mDone;
	bool mCallbacks;
	int mPMax;
	int mVMax;
	int mOMax;
	// A sampling timer that failed three times is left alone, so that it cannot fill the log.
	int mBusy[3];
	int mQuiet;

	Person mP[40];
	int mPOn[40];
	int mPId[40];
	int mPx[40];
	int mPy[40];
	int mPz[40];
	int mPn[40];
	Vehicle mV[24];
	int mVOn[24];
	int mVId[24];
	int mVx[24];
	int mVy[24];
	int mVz[24];
	int mVn[24];
	int mVr[24];
	GameObject mO[40];
	int mOOn[40];
	int mOId[40];
	int mOx[40];
	int mOy[40];
	int mOz[40];
	float mOwx[40];
	float mOwy[40];
	float mOwz[40];

	// What OnCheckMoveCollision answers for a mover: MCC_* + 1, or 0 for MCC_HALT_CONTINUE unlogged.
	int mPMcc[40];
	int mVMcc[24];

	void PbInit()
	{
		System::Log("PRB MADE @LETTER@");
		mT0 = 0;
		mUpd = 0;
		mStep = 0;
		mActLog = 0;
		mCollLog = 0;
		mMoveLog = 0;
		mTrigLog = 0;
		mShotLog = 0;
		mFin = 0;
		mEndSeen = 0;
		mDone = false;
		mCallbacks = true;
		mPMax = 0;
		mVMax = 0;
		mOMax = 0;
		mQuiet = 0;
		mBusy[0] = 0;
		mBusy[1] = 0;
		mBusy[2] = 0;
		for (int i = 0; i < 40; i++)
		{
			mPOn[i] = 0;
			mPId[i] = -1;
			mPx[i] = 0;
			mPy[i] = 0;
			mPz[i] = 0;
			mPn[i] = -1;
			mPMcc[i] = 0;
			mOOn[i] = 0;
			mOId[i] = -1;
			mOx[i] = 0;
			mOy[i] = 0;
			mOz[i] = 0;
			mOwx[i] = 0.f;
			mOwy[i] = 0.f;
			mOwz[i] = 0.f;
		}
		for (int j = 0; j < 24; j++)
		{
			mVOn[j] = 0;
			mVId[j] = -1;
			mVx[j] = 0;
			mVy[j] = 0;
			mVz[j] = 0;
			mVn[j] = -1;
			mVr[j] = 0;
			mVMcc[j] = 0;
		}
	}

	// A bool logged with %d carries junk above its low byte in the original.
	int B(bool Value)
	{
		if (Value)
			return 1;
		return 0;
	}

	int T(float Value)
	{
		return (int)(Value * 10.f);
	}

	int Ms()
	{
		return System::GetTickCount() - mT0;
	}

	// ---- making things -------------------------------------------------------------------

	void NewP(int I, const char *Proto, float X, float Y, float Z)
	{
		mP[I] = Game::CreatePerson(Proto, "prb_person");
		mP[I].SetPosition(Vector(X, Y, Z));
		mPId[I] = mP[I].GetID();
		mPOn[I] = 1;
		if (I >= mPMax)
			mPMax = I + 1;
		mPn[I] = -1;
		System::Log("PRB NEW p%d %d id %d type %d role %d", I, mUpd, mPId[I], mP[I].GetPersonType(), mP[I].GetRole());
	}

	void NewV(int I, const char *Proto, float X, float Y, float Z)
	{
		mV[I] = Game::CreateVehicle(Proto, "prb_vehicle");
		mV[I].SetPosition(Vector(X, Y, Z));
		mVId[I] = mV[I].GetID();
		mVOn[I] = 1;
		if (I >= mVMax)
			mVMax = I + 1;
		mVn[I] = -1;
		System::Log("PRB NEW v%d %d id %d type %d", I, mUpd, mVId[I], mV[I].GetVehicleType());
	}

	void NewO(int I, const char *Proto, float X, float Y, float Z)
	{
		mO[I] = Game::CreateObject(Proto, "prb_object");
		mOwx[I] = X;
		mOwy[I] = Y;
		mOwz[I] = Z;
		mO[I].SetPosition(Vector(X, Y, Z));
		mOId[I] = mO[I].GetID();
		mOOn[I] = 1;
		if (I >= mOMax)
			mOMax = I + 1;
		System::Log("PRB NEW o%d %d id %d", I, mUpd, mOId[I]);
	}

	void DelP(int I)
	{
		mPOn[I] = 0;
		mPMcc[I] = 0;
		if (mP[I].IsValid())
			Game::RemoveGameObject(&mP[I]);
	}

	void DelV(int I)
	{
		mVOn[I] = 0;
		mVMcc[I] = 0;
		if (mV[I].IsValid())
			Game::RemoveGameObject(&mV[I]);
	}

	void DelO(int I)
	{
		mOOn[I] = 0;
		if (mO[I].IsValid())
			Game::RemoveGameObject(&mO[I]);
	}

	// The first run's barrel did not move on SetPosition. Each object not where it was put is
	// moved another way, one way per step, and the log says which one worked.
	void FixObjects(int Way)
	{
		for (int i = 0; i < mOMax; i++)
		{
			if (mOOn[i] == 0 || !mO[i].IsValid())
				continue;
			Vector p = mO[i].GetPosition();
			float dx = p.x - mOwx[i];
			float dy = p.y - mOwy[i];
			if (dx > -20.f && dx < 20.f && dy > -20.f && dy < 20.f)
				continue;
			Vector w(mOwx[i], mOwy[i], mOwz[i]);
			System::Log("PRB FIX o%d %d at %d %d %d way %d", i, mUpd, T(p.x), T(p.y), T(p.z), Way);
			if (Way == 1)
			{
				mO[i].DisablePhysicsSimulation();
				mO[i].SetPosition(w);
			}
			if (Way == 2)
				mO[i].SetPhysicsPosition(w);
			if (Way == 3)
			{
				mO[i].EnablePhysicsSimulation(false, true);
				mO[i].SetPhysicsPosition(w);
				mO[i].SetPosition(w);
			}
			if (Way == 4)
			{
				mO[i].SetPlacementNone();
				mO[i].SetPosition(w);
				mO[i].UpdatePlacement();
			}
			Vector q = mO[i].GetPosition();
			System::Log("PRB FIX o%d %d now %d %d %d", i, mUpd, T(q.x), T(q.y), T(q.z));
		}
	}

	// ---- samples -------------------------------------------------------------------------

	void PbSample()
	{
		for (int i = 0; i < mPMax; i++)
		{
			if (mPOn[i] == 0)
				continue;
			if (!mP[i].IsValid())
			{
				mPOn[i] = 0;
				System::Log("PRB GONE p%d %d", i, mUpd);
				continue;
			}
			Vector p = mP[i].GetPosition();
			int n = mP[i].GetNumActions();
			if (T(p.x) != mPx[i] || T(p.y) != mPy[i] || T(p.z) != mPz[i] || n != mPn[i])
			{
				mPx[i] = T(p.x);
				mPy[i] = T(p.y);
				mPz[i] = T(p.z);
				mPn[i] = n;
				System::Log("PRB S p%d %d %d %d %d n %d", i, mUpd, mPx[i], mPy[i], mPz[i], n);
			}
		}
		for (int j = 0; j < mVMax; j++)
		{
			if (mVOn[j] == 0)
				continue;
			if (!mV[j].IsValid())
			{
				mVOn[j] = 0;
				System::Log("PRB GONE v%d %d", j, mUpd);
				continue;
			}
			Vector q = mV[j].GetPosition();
			int m = mV[j].GetNumActions();
			if (T(q.x) != mVx[j] || T(q.y) != mVy[j] || T(q.z) != mVz[j] || m != mVn[j])
			{
				mVx[j] = T(q.x);
				mVy[j] = T(q.y);
				mVz[j] = T(q.z);
				mVn[j] = m;
				System::Log("PRB S v%d %d %d %d %d n %d", j, mUpd, mVx[j], mVy[j], mVz[j], m);
			}
		}
		for (int k = 0; k < mOMax; k++)
		{
			if (mOOn[k] == 0)
				continue;
			if (!mO[k].IsValid())
			{
				mOOn[k] = 0;
				System::Log("PRB GONE o%d %d", k, mUpd);
				continue;
			}
			Vector r = mO[k].GetPosition();
			if (T(r.x) != mOx[k] || T(r.y) != mOy[k] || T(r.z) != mOz[k])
			{
				mOx[k] = T(r.x);
				mOy[k] = T(r.y);
				mOz[k] = T(r.z);
				System::Log("PRB S o%d %d %d %d %d n %d", k, mUpd, mOx[k], mOy[k], mOz[k], mO[k].GetNumActions());
			}
		}
	}

	// Vehicles' and objects' rotations, in a timer of their own.
	void PbRotations()
	{
		float a;
		float b;
		float c;
		float d;
		float e;
		float f;
		float g;
		float h;
		float k;
		for (int i = 0; i < mVMax; i++)
		{
			if (mVOn[i] == 0 || !mV[i].IsValid())
				continue;
			mV[i].GetRotation(a, b, c, d, e, f, g, h, k);
			int s = (int)(a * 1000.f) * 3 + (int)(b * 1000.f) * 5 + (int)(d * 1000.f) * 7;
			if (s != mVr[i])
			{
				mVr[i] = s;
				System::Log("PRB R v%d %d %d %d %d %d %d %d %d %d %d", i, mUpd, (int)(a * 1000.f), (int)(b * 1000.f), (int)(c * 1000.f), (int)(d * 1000.f), (int)(e * 1000.f), (int)(f * 1000.f), (int)(g * 1000.f), (int)(h * 1000.f), (int)(k * 1000.f));
			}
		}
	}

	void PbLives()
	{
		for (int i = 0; i < mPMax; i++)
		{
			if (mPOn[i] == 0 || !mP[i].IsValid())
				continue;
			System::Log("PRB L p%d %d life %d health %d inj %d dead %d heal %d class %d state %d car %d idle %d", i, mUpd, T(mP[i].GetLife()), T(mP[i].GetHealth()), B(mP[i].IsInjured()), B(mP[i].IsDead()), B(mP[i].IsHealing()), B(mP[i].IsClassified()), mP[i].GetState(), mP[i].GetEnteredCarID(), B(mP[i].IsIdle()));
		}
		for (int j = 0; j < mVMax; j++)
		{
			if (mVOn[j] == 0 || !mV[j].IsValid())
				continue;
			System::Log("PRB L v%d %d energy %d burn %d gone %d pass %d free %d %d idle %d", j, mUpd, T(mV[j].GetEnergy()), B(mV[j].IsBurning()), B(mV[j].IsDestroyed()), mV[j].GetNumPassengers(), mV[j].GetFreePassengers(), mV[j].GetFreeTransports(), B(mV[j].IsIdle()));
		}
	}

	// ---- the end --------------------------------------------------------------------------

	// Ends the mission in success, whose screens the player clicks through.
	void PbFinish()
	{
		System::Log("PRB END @LETTER@ %d ms %d money %d", mUpd, Ms(), Mission::GetMoneyLeft());
		mFin = 1;
		Mission::StartIntervalTimer("fin", 1.0f);
	}

	void PbFinStep()
	{
		mFin = mFin + 1;
		if (mFin >= 3)
		{
			mDone = true;
			System::Log("PRB DONE %d", mUpd);
			Mission::StopTimer("fin");
		}
	}

	// ---- the steps ------------------------------------------------------------------------

	// Logged first, so that the log of a game that crashed ends at the step that did it. run.ps1
	// leaves that step out of the next try.
	void PbNext()
	{
		mStep = mStep + 1;
		if (false) // steps left out
		{
			System::Log("PRB SKIP %d", mStep);
			return;
		}
		System::Log("PRB STEP %d", mStep);
		PbStep(mStep);
	}

	// ---- what the engine calls -----------------------------------------------------------

	void PbStart()
	{
		mT0 = System::GetTickCount();
		System::Log("PRB START @LETTER@ version 3 upd %d", mUpd);
		Mission::StartIntervalTimer("probe", 0.5f);
		Mission::StartIntervalTimer("samp", 0.05f);
		Mission::StartIntervalTimer("samr", 0.05f);
		Mission::StartIntervalTimer("slow", 0.5f);
	}

	void Update()
	{
		mUpd = mUpd + 1;
		if (mDone && mEndSeen < 5)
			System::Log("PRB AFTER Update %d", mUpd);
		if (mStep > 0 && !mDone)
			PbWatch();
	}

	// A cutscene stops the timers that run when it starts. Two seconds without one, and until
	// they fire again, Update takes the steps in their place.
	void PbWatch()
	{
		mQuiet = mQuiet + 1;
		if (mQuiet < 40)
			return;
		if (mQuiet == 40)
			System::Log("PRB STALL %d step %d cutscene %d", mUpd, mStep, B(Mission::IsCutSceneRunning()));
		if (mFin > 0 && mUpd % 20 == 0)
			PbFinStep();
		if (mUpd % 10 == 0)
			PbNext();
		if (mBusy[0] < 3)
		{
			mBusy[0] = mBusy[0] + 1;
			PbSample();
			PbFast();
			mBusy[0] = 0;
		}
	}

	// A line for the player, on the screen and in run.ps1's window.
	void Say(const char *Text)
	{
		System::Log("PRB SAY %s", Text);
		Mission::PlayHint(Text);
	}

	void OnTimer(const char *Timer, float Time)
	{
		if (mDone && mEndSeen < 5)
			System::Log("PRB AFTER timer %d", mUpd);
		switch(Timer)
		{
			case "samp":
			{
				if (mBusy[0] < 3)
				{
					mBusy[0] = mBusy[0] + 1;
					PbSample();
					PbFast();
					mBusy[0] = 0;
				}
			}
			break;
			case "samr":
			{
				if (mBusy[1] < 3)
				{
					mBusy[1] = mBusy[1] + 1;
					PbRotations();
					mBusy[1] = 0;
				}
			}
			break;
			case "slow":
			{
				if (mBusy[2] < 3)
				{
					mBusy[2] = mBusy[2] + 1;
					PbLives();
					PbSlow();
					mBusy[2] = 0;
				}
			}
			break;
			case "probe":
			{
				if (mQuiet >= 40)
					System::Log("PRB STALL over %d", mUpd);
				mQuiet = 0;
				if (mStep % 10 == 9)
					System::Log("PRB CLOCK %d step %d ms %d", mUpd, mStep + 1, Ms());
				PbNext();
			}
			break;
			case "fin":
			{
				PbFinStep();
			}
			break;
			default:
			{
				PbTimer(Timer);
			}
			break;
		}
	}

	MissionState GetMissionState()
	{
		if (mDone)
		{
			if (mEndSeen < 5)
				System::Log("PRB AFTER GetMissionState %d", mUpd);
			mEndSeen = mEndSeen + 1;
			return MISSION_SUCCEEDED;
		}
		return MISSION_RUNNING;
	}

	const char *GetFailReason()
	{
		System::Log("PRB GetFailReason %d", mUpd);
		return "UNKNOWN";
	}

	const char *GetFailComment()
	{
		System::Log("PRB GetFailComment %d", mUpd);
		return "SUPERV_M01_FAIL01";
	}

	const char *GetSuccessComment(Mission::MissionScoring *scoring)
	{
		System::Log("PRB SCORE %d efficiency %d time %d budget %d things %d persons %d", mUpd, (int)(scoring->Efficiency * 1000.f), (int)(scoring->TimeResult * 1000.f), (int)(scoring->BudgetResult * 1000.f), (int)(scoring->ThingsResult * 1000.f), (int)(scoring->PersonResult * 1000.f));
		System::Log("PRB SCORE money %d missiontime %d injured %d dead %d burnt o %d v %d h %d", Mission::GetMoneyLeft(), (int)(Mission::GetMissionTime() * 1000.f), Mission::GetCounter("Person injuries"), Mission::GetCounter("Person deaths"), Mission::GetCounter("Burnt Objects"), Mission::GetCounter("Burnt Vehicles"), Mission::GetCounter("Burnt Houses"));
		return Mission::GetDefaultCommentForEfficiency(scoring->Efficiency);
	}

	void OnTrigger(const char *Trigger, Actor *Collider)
	{
		if (!mCallbacks)
			return;
		if (mTrigLog > 1500)
			return;
		mTrigLog = mTrigLog + 1;
		System::Log("PRB TRIG %d %s id %d", mUpd, Trigger, Collider->GetID());
	}

	void OnCollision(GameObject *a, GameObject *b)
	{
		if (!mCallbacks || mCollLog > 4000)
			return;
		mCollLog = mCollLog + 1;
		int ia = -1;
		int ib = -1;
		if (a)
			ia = a->GetID();
		if (b)
			ib = b->GetID();
		System::Log("PRB COLL %d %d %d", mUpd, ia, ib);
	}

	void OnPhysicsEvent(GameObject *Obj)
	{
		int id = -1;
		if (Obj)
			id = Obj->GetID();
		System::Log("PRB PHYSEVENT %d %d", mUpd, id);
	}

	MoveCollCheck OnCheckMoveCollision(GameObject *Mover, Actor *Other)
	{
		int id = Mover->GetID();
		int oid = Other->GetID();
		int answer = 0;
		for (int i = 0; i < mPMax; i++)
		{
			if (mPOn[i] == 1 && mPId[i] == id)
				answer = mPMcc[i];
		}
		for (int j = 0; j < mVMax; j++)
		{
			if (mVOn[j] == 1 && mVId[j] == id)
				answer = mVMcc[j];
		}
		if (mMoveLog < 4000)
		{
			mMoveLog = mMoveLog + 1;
			System::Log("PRB MCC %d mover %d n %d other %d type %d answer %d", mUpd, id, Mover->GetNumActions(), oid, Other->GetType(), answer - 1);
		}
		if (answer == 2)
			return MCC_IGNORE_CONTINUE;
		if (answer == 3)
			return MCC_HALT_DONE;
		if (answer == 4)
			return MCC_IGNORE_DONE;
		if (answer == 5)
			return MCC_HALT_CLEARLIST;
		if (answer == 6)
			return MCC_IGNORE_CLEARLIST;
		return MCC_HALT_CONTINUE;
	}

	void LogAct(const char *What, const char *Action, ActionCallback *Data)
	{
		if (!mCallbacks || mActLog > 6000)
			return;
		mActLog = mActLog + 1;
		System::Log("PRB ACT %s %d %s %d p %d %d %d %d", What, mUpd, Action, Data->Owner->GetID(), Data->Parameters[0].iValue, Data->Parameters[1].iValue, Data->Parameters[2].iValue, Data->Parameters[3].iValue);
	}

	ActionCallbackResult OnPreAction(const char *Action, ActionCallback *Data)
	{
		LogAct("pre", Action, Data);
		return ACTION_CONTINUE;
	}

	ActionCallbackResult OnPostAction(const char *Action, ActionCallback *Data)
	{
		LogAct("post", Action, Data);
		return ACTION_CONTINUE;
	}

	ActionCallbackResult OnAbortAction(const char *Action, ActionCallback *Data)
	{
		LogAct("abort", Action, Data);
		return ACTION_CONTINUE;
	}

	bool OnStartBurning(GameObject *Obj)
	{
		System::Log("PRB BURN start %d id %d", mUpd, Obj->GetID());
		return true;
	}

	bool OnStopBurning(GameObject *Obj)
	{
		System::Log("PRB BURN stop %d id %d status %d", mUpd, Obj->GetID(), Obj->GetBurningStatus());
		return true;
	}

	bool OnExplode(GameObject *Obj)
	{
		System::Log("PRB EXPLODE %d id %d", mUpd, Obj->GetID());
		return true;
	}

	void OnPersonInjured(Person *Injured)
	{
		System::Log("PRB INJURED %d id %d life %d", mUpd, Injured->GetID(), T(Injured->GetLife()));
	}

	void OnPersonKilled(Person *Killed)
	{
		System::Log("PRB KILLED %d id %d", mUpd, Killed->GetID());
	}

	void OnMissionLeft(GameObject *Obj)
	{
		System::Log("PRB LEFT %d id %d type %d money %d", mUpd, Obj->GetID(), Obj->GetType(), Mission::GetMoneyLeft());
	}

	bool OnHit(GameObject *Shooter, GameObject *HitObject, Vector *HitPoint)
	{
		if (mShotLog > 1500)
			return true;
		mShotLog = mShotLog + 1;
		int sid = -1;
		int hid = -1;
		if (Shooter)
			sid = Shooter->GetID();
		if (HitObject)
			hid = HitObject->GetID();
		System::Log("PRB HIT %d shooter %d hit %d at %d %d %d", mUpd, sid, hid, T(HitPoint->x), T(HitPoint->y), T(HitPoint->z));
		return true;
	}

	void OnGangsterWarning(Person *Gangster)
	{
		System::Log("PRB WARNING %d id %d", mUpd, Gangster->GetID());
	}
