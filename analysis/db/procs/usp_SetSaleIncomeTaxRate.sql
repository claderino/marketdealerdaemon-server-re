-- ===========================================================
-- Title		:	usp_SetSaleIncomeTaxRate
-- Author		:	Á¤½Ã¿µ / Seeyoung Jeong (sonador@ncsoft.com)
-- Create date	:	2013-06-13
-- Description	:	´ÜÀ§ ÆÇ¸Å ¼öÀÔ ¼¼À² ¼³Á¤
-- ===========================================================
CREATE PROCEDURE dbo.usp_SetSaleIncomeTaxRate
(
	@Interval_1		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_1		INT		= NULL,	-- percentage
	@Interval_2		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_2		INT		= NULL,	-- percentage
	@Interval_3		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_3		INT		= NULL,	-- percentage
	@Interval_4		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_4		INT		= NULL,	-- percentage
	@Interval_5		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_5		INT		= NULL,	-- percentage
	@Interval_6		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_6		INT		= NULL,	-- percentage
	@Interval_7		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_7		INT		= NULL,	-- percentage
	@Interval_8		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_8		INT		= NULL,	-- percentage
	@Interval_9		BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_9		INT		= NULL,	-- percentage
	@Interval_10	BIGINT	= NULL,	-- [Interval, _)
	@TaxRate_10		INT		= NULL	-- percentage
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
			
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		DECLARE	@newTaxRate TABLE
		(
			Interval	BIGINT	NOT NULL	CHECK (Interval >= 0),
			TaxRate		INT		NOT NULL	CHECK (TaxRate BETWEEN 0 AND 99),
			UNIQUE	(Interval ASC)
		);
		
		DECLARE	@intervalCount	INT = 0,
				@resultCount	INT = 0;

		INSERT INTO	@newTaxRate
		SELECT	Interval,
				TaxRate
		FROM	(
					VALUES
					(@Interval_1, 	@TaxRate_1),
					(@Interval_2, 	@TaxRate_2),
					(@Interval_3, 	@TaxRate_3),
					(@Interval_4, 	@TaxRate_4),
					(@Interval_5, 	@TaxRate_5),
					(@Interval_6, 	@TaxRate_6),
					(@Interval_7, 	@TaxRate_7),
					(@Interval_8, 	@TaxRate_8),
					(@Interval_9, 	@TaxRate_9),
					(@Interval_10,	@TaxRate_10)
				)	Paramter	(
					Interval,
					TaxRate
				)
		WHERE	COALESCE(Interval, TaxRate) IS NOT NULL;
		SET	@intervalCount	= @@ROWCOUNT;
		
		IF	NOT EXISTS	(	SELECT	1
							FROM	@newTaxRate
							WHERE	Interval = 0	)
			RAISERROR(N'there is no base tax rate', 16, @ERR_FAILURE);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN;
		
		BEGIN
			IF	EXISTS	(	SELECT	1
							FROM	(
										SELECT	1	DummyKey,
												MAX(TaxRate)	MaxTaxRate
										FROM	@newTaxRate
									)	NewTaxRate
									INNER JOIN
									(
										SELECT	1	DummyKey,
												MAX(TaxRate)	MaxTaxRate
										FROM	dbo.SaleIncomeTaxRate
										WITH	(TABLOCKX)
									)	SaleIncome
									ON	SaleIncome.DummyKey		= NewTaxRate.DummyKey
									INNER JOIN
									(
										SELECT	1	DummyKey,
												MAX(TaxRate)	MaxTaxRate
										FROM	dbo.GrossIncomeTaxRate
										WITH	(TABLOCKX)
									)	GrossIncome
									ON	GrossIncome.DummyKey	= NewTaxRate.DummyKey
							WHERE	(NewTaxRate.MaxTaxRate + GrossIncome.MaxTaxRate) >= 100	)
				RAISERROR(N'tax rate sumation overflow', 16, @ERR_FAILURE);
			
			DELETE
			FROM	dbo.SaleIncomeTaxRate;
			
			INSERT INTO	dbo.SaleIncomeTaxRate (
				Interval,
				TaxRate
			)
			SELECT	Interval,
					TaxRate
			FROM	@newTaxRate;
			SET	@resultCount	= @@ROWCOUNT;
			IF	(@intervalCount != @resultCount)
				RAISERROR(N'interval count is not same, intervalCount:%d, resultCount:%d', 16, @ERR_FAILURE, @intervalCount, @resultCount);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
